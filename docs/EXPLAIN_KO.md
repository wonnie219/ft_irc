# `CommandContext` 브로드캐스트 설계 (`broadcastChannel` vs `broadcastPeers`)

[CommandContext.hpp](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/include/CommandContext.hpp) / [CommandContext.cpp](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/CommandContext.cpp)에는 두 종류의 브로드캐스트 헬퍼가 분리되어 있습니다.

```cpp
void broadcastChannel(const Channel& chan, const std::string& raw, int excludeFd = -1) const;
void broadcastPeers(const Client& client, const std::string& raw, bool includeSelf) const;
```

---

## 1. 왜 두 메서드를 분리했는가?

IRC 이벤트는 **전파 기준(Scope)** 이 서로 다른 두 범주로 나뉩니다.

| 구분 | `broadcastChannel` | `broadcastPeers` |
| :--- | :--- | :--- |
| **전파 기준** | **특정 단일 채널 1개** (`Channel`) | **특정 유저가 공유하는 모든 채널의 피어 합집합** (`Client`) |
| **대상 산출** | `chan.getMembers()` 직접 순회 | `channels->getChannelsOf(selfFd)`로 모든 채널을 모아 `std::set<int>`으로 **중복 제거** |
| **대표 명령** | `JOIN`, `PART`, `PRIVMSG #ch`, `NOTICE #ch`, `TOPIC`, `KICK`, `MODE` | 등록 후 `NICK` 변경, `QUIT`, `onDisconnect` |

### `broadcastPeers`를 `broadcastChannel` 반복 호출로 대체할 수 없는 이유
1. **중복 수신 방지 (Deduplication)**:
   - Alice와 Bob이 `#a`, `#b` 두 채널에 동시에 가입해 있을 때 Alice가 `NICK` 변경이나 `QUIT`을 수행하면, 각 채널에 `broadcastChannel`을 호출할 경우 Bob이 동일한 `NICK`/`QUIT` 라인을 **2번 중복 수신**하게 됩니다.
   - `broadcastPeers`는 공유 채널들의 멤버 `fd`를 `std::set<int> targets`에 모아 **유저당 정확히 1회만** 전송합니다.
2. **채널 미가입 유저 지원**:
   - Alice가 어떤 채널에도 가입하지 않은 상태에서 `NICK`을 변경해도, 본인 클라이언트 상태 갱신을 위해 `:old!u@h NICK :new` 에코를 받아야 합니다. `broadcastPeers(..., true)`는 소속 채널이 0개여도 본인에게 정상 전송합니다.

---

## 2. 마지막 인자는 각각 언제 사용되는가?

### A. `broadcastChannel(chan, raw, int excludeFd = -1)`
단일 채널 멤버 중 **특정 1명(보통 발신자)을 제외할지 여부**를 결정합니다.

| 인자 값 | 의미 | 사용 명령 | 이유 (RFC 2812) |
| :--- | :--- | :--- | :--- |
| **생략 (`-1`)** | **발신자 포함 채널 전원 전송** (유효 소켓 `fd >= 0`과 일치하지 않으므로 전원 수신) | `JOIN`, `PART`, `JOIN 0`, `TOPIC` 변경, `KICK`, `MODE` 변경 | 채널 상태 변경 이벤트는 명령을 실행한 본인도 서버 확정(echo)을 받아야 클라이언트 UI/멤버 목록이 동기화됨 |
| **`client.getFd()`** | **발신자 1명 제외, 나머지 멤버에게만 전송** | `PRIVMSG #chan`, `NOTICE #chan` | 채팅 메시지는 발신자 클라이언트가 로컬 화면에 이미 출력하므로 서버가 되돌려 보내면 본인 창에 메시지가 2번 표시됨 |

```cpp
// 예 1) JOIN / PART / TOPIC / KICK / MODE — 발신자 포함 전원
ctx.broadcastChannel(chan, raw);

// 예 2) PRIVMSG #42Gyeongsan :hello — 발신자 제외
ctx.broadcastChannel(chan, raw, client.getFd());
```

---

### B. `broadcastPeers(client, raw, bool includeSelf)`
공유 채널 피어들에게 전파할 때 **이벤트 주체(`client`) 본인도 함께 받을지 여부**를 결정합니다.

| 인자 값 | 의미 | 사용 명령 | 이유 (RFC 2812) |
| :--- | :--- | :--- | :--- |
| **`true`** | **본인 + 공유 채널 피어 전원** (각 1회) | 등록 후 `NICK` 변경 | 본인의 닉네임 변경이 서버에서 승인되었음을 클라이언트에 알리기 위해 본인에게도 `:old!u@h NICK :new` 에코 필요 |
| **`false`** | **본인 제외, 공유 채널 피어에게만** (각 1회) | `QUIT`, 비정상 단절(`onDisconnect`) | 정상 `QUIT` 시 본인에게는 `QUIT` 브로드캐스트 대신 `ERROR :Closing Link: ...`를 전송 후 연결을 닫고, 비정상 단절 시에는 본인 소켓이 이미 끊긴 상태이므로 피어에게만 전파 |

```cpp
// 예 1) NICK 변경 — 본인 포함 + 공유 채널 피어 (중복 1회)
ctx.broadcastPeers(client, nickRaw, true);

// 예 2) QUIT / onDisconnect — 본인 제외 + 공유 채널 피어 (중복 1회)
ctx.broadcastPeers(client, quitRaw, false);
```

---

# `CommandDispatcher` vs `ACommand::execute()` 에러 처리 역할 분담

`requiresRegistration()`(`451`)과 `minParams()`(`461`)는 `ReplyBuilder` 자체가 아니라 **[CommandDispatcher::dispatch()](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/CommandDispatcher.cpp#L48-L74)** 가 실행 전 공통 가드(Template Method 패턴)로 검사하며, `CommandContext::sendNumeric()` → `ReplyBuilder::buildNumeric()`을 통해 응답을 전송합니다.

## 1. 구분 기준 (언제 Dispatcher에 맡기고, 언제 `execute()`로 내리는가?)

1. **`CommandDispatcher`에 맡기는 경우 (공통 정적 가드)**
   - 미등록 클라이언트 차단 시 표준 `451 ERR_NOTREGISTERED`를 보내도 되는 명령 → `requiresRegistration() = true`
   - 명령 실행에 필요한 **고정 최소 파라미터 개수** 미달 시 표준 `461 ERR_NEEDMOREPARAMS`를 보내도 되는 명령 → `minParams() = N`
2. **`execute()`에서 직접 처리하는 경우 (3가지 예외 패턴 + 도메인 검증)**
   - **패턴 A — RFC 2812가 `461` 대신 전용 에러 코드를 요구할 때**: `NICK`(`431`), `PING`(`409`), `PRIVMSG`(`411`/`412`)는 `minParams() = 0`으로 두어 Dispatcher의 `461`을 우회하고 `execute()`에서 RFC 전용 코드를 반환합니다.
   - **패턴 B — 모든 자동 오류 응답을 억제해야 할 때**: `NOTICE`는 RFC 2812 §3.3.2에 따라 `451`·`461`조차 보내면 안 되므로 `requiresRegistration() = false`, `minParams() = 0`으로 두고 `execute()` 내부에서 모든 오류를 조용히 무시합니다.
   - **패턴 C — 정적 개수가 아니라 내용/문맥에 따라 `461`이 결정될 때**: `USER`(빈 `username`), `KICK`(쉼표 분리 후 채널·유저 개수 불일치), `MODE`(플래그별 동적 파라미터 누락)는 최소 개수는 Dispatcher가, 동적 검증은 `execute()`가 담당합니다.
   - **도메인·권한 검증 에러** (`401`/`403`/`404`/`441`/`442`/`443`/`462`/`464`/`467`/`471`/`472`/`473`/`475`/`482`/`501`/`502`): 레지스트리 조회와 채널 상태에 의존하므로 항상 각 명령의 `execute()`(또는 `IModeHandler::apply()`)가 처리합니다.

---

## 2. 전체 16개 명령어 에러 처리 분담표

| 명령어 | Dispatcher `requiresRegistration()` (`451`) | Dispatcher `minParams()` (`461`) | `execute()`에서 직접 처리하는 인자·등록·도메인 에러 | 설계 근거 |
| :--- | :---: | :---: | :--- | :--- |
| **`PASS`** | `false` | `1` (`461`) | `462`(이미 등록), `464`(비번 불일치) | 등록 전 실행 필수 |
| **`NICK`** | `false` | **`0`** | **`431`**(닉 미입력/빈 닉), `432`(형식), `433`(중복) | 등록 전 실행 필수 + RFC §3.1.2 전용 코드 `431` (패턴 A) |
| **`USER`** | `false` | `4` (`461`) | `462`(이미 등록), **`461`**(빈 `username`) | 고정 4개는 Dispatcher, 빈 문자열 방어는 `execute()` (패턴 C) |
| **`CAP`** | `false` | `1` (`461`) | 없음 (미지원 서브커맨드 무시) | IRCv3 등록 전 협상 |
| **`QUIT`** | `false` | `0` | 없음 (사유 생략 시 `"Client Quit"`) | 등록 전에도 언제든 종료 가능 |
| **`PING`** | `true` (`451`) | **`0`** | **`409`**(origin 누락/빈 문자열) | RFC §3.7.2 전용 코드 `409` (패턴 A) |
| **`PONG`** | `true` (`451`) | `0` | 없음 (no-op) | 응답 수신 전용 |
| **`JOIN`** | `true` (`451`) | `1` (`461`) | `403`, `471`, `473`, `475` | 최소 1개(`<channel>` 또는 `"0"`) 필수 |
| **`PART`** | `true` (`451`) | `1` (`461`) | `403`, `442` | 최소 1개(`<channel>`) 필수 |
| **`NAMES`** | `true` (`451`) | `0` | 없음 (없는 채널도 `366`만 반환) | 인자 생략 시 전체 채널 목록 조회 허용 (RFC §3.2.5) |
| **`PRIVMSG`** | `true` (`451`) | **`0`** | **`411`**(대상 누락), **`412`**(본문 누락/빈 본문), `401`, `404` | RFC §3.3.1 전용 코드 `411`/`412` (패턴 A) |
| **`NOTICE`** | **`false`** | **`0`** | **없음 (전부 침묵 처리)** | RFC §3.3.2: `451`/`461` 포함 모든 오류 응답 금지 (패턴 B) |
| **`TOPIC`** | `true` (`451`) | `1` (`461`) | `403`, `442`, `482` | 인자 1개 조회(`331`/`332`), 2개 변경 |
| **`INVITE`** | `true` (`451`) | `2` (`461`) | `401`, `403`, `442`, `443`, `482` | `<nick> <channel>` 2개 필수 |
| **`KICK`** | `true` (`451`) | `2` (`461`) | **`461`**(채널/유저 개수 불일치), `403`, `442`, `482`, `441` | 최소 2개는 Dispatcher, 쉼표 분리 쌍 검증은 `execute()` (패턴 C) |
| **`MODE`** | `true` (`451`) | `1` (`461`) | **`461`**(플래그별 필수 인자 누락), `401`/`403`/`441`/`467`/`472`/`482`/`501`/`502` | 최소 1개는 Dispatcher, 플래그별 동적 파라미터는 `execute()` (패턴 C) |

---

# `MODE` 전략 패턴 & 핸들러 5종 비교 (`IModeHandler` · `ModeHandlers`)

채널 `MODE`는 `ModeCommand`가 문자열 파싱·권한(`482`)·부호 압축 브로드캐스트를 담당하고, 각 플래그(`+i/+t/+k/+o/+l`)의 파라미터 요구 여부와 적용 규칙은 **[IModeHandler](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/include/IModeHandler.hpp)** 인터페이스를 구현한 5개 전략 클래스([ModeHandlers.hpp](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/include/ModeHandlers.hpp) / [ModeHandlers.cpp](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp))로 분리되어 있습니다.

## 1. `ModeCommand` ↔ `IModeHandler` 협업 계약

[ModeCommand::executeChannelMode()](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeCommand.cpp#L188-L242)는 `modeStr`를 한 글자씩 순회하며 각 핸들러의 3개 메서드를 순서대로 호출합니다.

```cpp
virtual bool needsParam(bool adding) const = 0;
virtual bool acceptsOptionalParam(bool adding) const = 0;
virtual bool apply(CommandContext& ctx,
                   Channel& chan,
                   const Client& actor,
                   bool adding,
                   const std::string& param,
                   std::string& outApplied) = 0;
```

1. **`needsParam(adding)`**: `true`인데 남은 인자가 없으면 `461 ERR_NEEDMOREPARAMS`를 보내고 해당 플래그를 건너뜁니다.
2. **`acceptsOptionalParam(adding)`**: `needsParam`이 `false`일 때, 남은 인자가 있으면 선택적으로 소비할지 결정합니다.
3. **`apply(...)`**: 실제로 채널 상태가 바뀐 경우에만 `true`를 반환합니다. `true`인 플래그만 부호(`+`/`-`)를 압축해 `appliedModes`에 누적하고, 루프 종료 후 변경 사항이 1개 이상일 때만 `broadcastChannel`로 1줄 브로드캐스트합니다.

---

## 2. 핸들러 5종 상세 비교표

| 핸들러 클래스 (플래그) | `+` 파라미터 | `-` 파라미터 | 발생 가능 에러 코드 | 상태 변경 검증 · `outApplied` 출력 규칙 |
| :--- | :---: | :---: | :--- | :--- |
| **[`InviteModeHandler`](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp#L66-L94)** (`i`) | 없음 | 없음 | 없음 | `chan.isInviteOnly() == adding`이면 `false`(무시). 변경 시 `setInviteOnly(adding)`, `outApplied` 비움. |
| **[`TopicModeHandler`](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp#L100-L128)** (`t`) | 없음 | 없음 | 없음 | `chan.isTopicRestricted() == adding`이면 `false`(무시). 변경 시 `setTopicRestricted(adding)`, `outApplied` 비움. |
| **[`KeyModeHandler`](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp#L134-L177)** (`k`) | **필수** | **선택** | `467 ERR_KEYSET` (`+k` 시 이미 키 존재) | • **`+k`**: 키 있으면 `467`, `IrcCaseMapping::isValidKey(param)` 실패 시 조용히 무시(`false`), 성공 시 `outApplied = param`.<br>• **`-k`**: 키 없으면 `false`. 있으면 `clearKey()` 후 `param`이 비면 `outApplied` 생략, 유효 키면 `param`, 아니면 `"*"`. |
| **[`OperatorModeHandler`](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp#L183-L222)** (`o`) | **필수** | **필수** | `401 ERR_NOSUCHNICK`<br>`441 ERR_USERNOTINCHANNEL` | 미등록/없는 닉네임이면 `401`, 비멤버면 `441`, 이미 동일 Op 상태면 `false`. 성공 시 `setOperator` 후 `outApplied = target->getNickname()`. |
| **[`LimitModeHandler`](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeHandlers.cpp#L228-L265)** (`l`) | **필수** | 없음 | 없음 | • **`+l`**: `parsePositiveLimit` (`1` 이상 정수, `size_t` 오버플로 방어) 실패 또는 기존 `getUserLimit() == limit`이면 `false`. 성공 시 `outApplied = formatSize(limit)`.<br>• **`-l`**: 제한 없으면 `false`. 있으면 `clearUserLimit()`, `outApplied` 비움. |

---

## 3. 핵심 설계 포인트 4가지

1. **왜 `-k`만 `acceptsOptionalParam(false) == true`인가?**
   - `nc` 같은 수동 테스트에서는 `MODE #chan -k`처럼 키 없이 보내고, Irssi 같은 클라이언트는 `MODE #chan -k *` 또는 복합 모드 `MODE #chan -ko oldkey bob`처럼 인자를 붙여서 보냅니다.
   - `acceptsOptionalParam(!adding)` 덕분에 bare `-k`도 `461` 없이 통과하고, `-ko * bob`에서도 `*`를 정확히 `-k`가 소비해 다음 `-o`에 `bob`이 밀리지 않고 정렬됩니다.
2. **왜 이미 같은 상태일 때 `apply()`가 `false`를 반환하는가? (Idempotency)**
   - 이미 `+i`인 채널에 `MODE #chan +i`를 다시 실행해도 채널 상태 변화가 없으므로 `false`를 반환해 불필요한 `MODE` 브로드캐스트를 막습니다.
3. **왜 `+o`/`-o`에서 `outApplied`에 입력값 대신 `target->getNickname()`을 넣는가?**
   - 클라이언트가 `MODE #chan +o ALICE`처럼 대소문자를 다르게 입력해도, 브로드캐스트 이벤트에는 레지스트리에 등록된 정확한 대소문자(`Alice`)를 실어 보내기 위함입니다.
4. **OOM 안전 소유권**
   - [ModeCommand::ModeCommand()](file:///home/jinwoki2/Desktop/github/circle_5/ft_irc/src/ModeCommand.cpp#L67-L97)는 5개 핸들러를 `new`로 생성해 `_handlers` 맵에 등록하는 도중 `std::bad_alloc`이 발생해도 `registerHandler()`/`clearHandlers()`의 `try/catch`가 이미 할당된 포인터를 누수 없이 해제합니다.

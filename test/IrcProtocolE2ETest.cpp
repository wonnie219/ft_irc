#include "CppUTest/TestHarness.h"
#include <string>
#include "FailingNewAllocator.hpp"
#include "IProtocol.hpp"
#include "IrcProtocol.hpp"
#include "SpySender.hpp"
#include "StubClock.hpp"

TEST_GROUP(IrcProtocolE2E)
{
	SpySender*		sender;
	StubClock*		clock;
	IrcProtocol*	protocolImpl;
	IProtocol*		proto;

	void	setup()
	{
		sender = new SpySender();
		clock = new StubClock(1700000000, "Mon Nov 30 2026");
		protocolImpl = new IrcProtocol("secret", *clock, "irc.ft.42");
		proto = protocolImpl;
		proto->setSender(sender);
	}

	void	teardown()
	{
		delete protocolImpl;
		delete clock;
		delete sender;
	}

	void	completeRegistration(int fd, const std::string& nick)
	{
		proto->onMessage(fd, "PASS secret");
		proto->onMessage(fd, "NICK " + nick);
		proto->onMessage(fd, "USER " + nick + " 0 * :" + nick + " Real");
		sender->sent.clear();
		sender->closed.clear();
	}

	void	registerClient(int fd, const std::string& nick, const std::string& host = "localhost")
	{
		proto->onConnect(fd, host);
		this->completeRegistration(fd, nick);
	}

	bool	hasNumeric(int fd, const std::string& code) const
	{
		std::string	needle = " " + code + " ";

		for (std::size_t i = 0; i < sender->sent.size(); ++i) {
			if (sender->sent[i].fd == fd && sender->sent[i].data.find(needle) != std::string::npos)
				return (true);
		}
		return (false);
	}
};

// Boundary Guards: NULL sender, unknown fd, empty host fallback, empty/NUL lines, 421

TEST(IrcProtocolE2E, HandlesNullSenderEmptyHostMalformedLinesAndUnknownCommands)
{
	// NULL sender safely ignores onMessage, and onDisconnect still cleans up state without crashing.
	registerClient(4, "alice");
	proto->onMessage(4, "JOIN #42Gyeongsan");
	sender->sent.clear();

	proto->setSender(NULL);
	proto->onMessage(4, "PING token");
	proto->onDisconnect(4);
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// Re-attach sender: old nick "alice" and channel were cleaned up while sender was NULL.
	proto->setSender(sender);
	proto->onMessage(99, "PING ghost");
	proto->onDisconnect(99);
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// Empty host falls back to "localhost" so prefix stays RFC-valid.
	registerClient(4, "alice", "");
	proto->onMessage(4, "JOIN #42Gyeongsan");
	STRCMP_EQUAL(":alice!alice@localhost JOIN #42Gyeongsan\r\n", sender->sent[0].data.c_str());

	// Empty, whitespace-only, and NUL-containing lines are silently ignored.
	sender->sent.clear();
	proto->onMessage(4, "");
	proto->onMessage(4, "   ");
	proto->onMessage(4, std::string("PING a") + '\0' + "b");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// Unknown command returns 421 for both unregistered and registered clients.
	proto->onConnect(5, "localhost");
	proto->onMessage(5, "FOOBAR");
	proto->onMessage(4, "FOOBAR");
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 421 * FOOBAR :Unknown command\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL(":irc.ft.42 421 alice FOOBAR :Unknown command\r\n", sender->sent[1].data.c_str());
}

// All 16 Mandatory Commands Wiring Check (Zero 421 Responses)

TEST(IrcProtocolE2E, AllSixteenCommandsAreWiredIntoDispatcher)
{
	registerClient(4, "alice");

	const char*	lines[] = {
		"PASS secret",
		"NICK alice2",
		"USER u 0 * :r",
		"CAP LIST",
		"PING tok",
		"PONG tok",
		"JOIN #42Gyeongsan",
		"TOPIC #42Gyeongsan",
		"MODE #42Gyeongsan",
		"NAMES #42Gyeongsan",
		"PRIVMSG #42Gyeongsan :hi",
		"NOTICE #42Gyeongsan :hi",
		"INVITE ghost #42Gyeongsan",
		"KICK #42Gyeongsan ghost",
		"PART #42Gyeongsan",
		"QUIT :done"
	};

	for (std::size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i)
		proto->onMessage(4, lines[i]);

	CHECK_FALSE(hasNumeric(4, "421"));
	UNSIGNED_LONGS_EQUAL(1, sender->closed.size());
	LONGS_EQUAL(4, sender->closed[0]);
}

// E2E Scenario A: Registration Order Variants, CAP, StubClock 003, Lowercase & Prefix Spoofing

TEST(IrcProtocolE2E, RegistrationOrderVariantsCapStubClockAndSpoofedPrefixDefense)
{
	// USER -> NICK -> wrong PASS (464) -> valid PASS completes welcome burst with StubClock date.
	proto->onConnect(4, "host.a");
	proto->onMessage(4, "CAP LS 302");
	proto->onMessage(4, "USER alice 0 * :Alice");
	proto->onMessage(4, "NICK alice");
	proto->onMessage(4, "PASS wrong");
	CHECK_TRUE(hasNumeric(4, "464"));

	sender->sent.clear();
	proto->onMessage(4, "PASS secret");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size()); // deferred by CAP LS

	proto->onMessage(4, "cap end"); // lowercase command
	UNSIGNED_LONGS_EQUAL(4, sender->sent.size());
	STRCMP_EQUAL(
		":irc.ft.42 003 alice :This server was created Mon Nov 30 2026\r\n",
		sender->sent[2].data.c_str());

	// Lowercase command + client-supplied spoofed prefix ignored in favor of real client prefix.
	registerClient(5, "bob", "host.b");
	proto->onMessage(4, "join #42Gyeongsan");
	proto->onMessage(5, "join #42Gyeongsan");
	sender->sent.clear();

	proto->onMessage(4, ":spoofed!evil@fake PRIVMSG #42Gyeongsan :hello");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	LONGS_EQUAL(5, sender->sent[0].fd);
	STRCMP_EQUAL(":alice!alice@host.a PRIVMSG #42Gyeongsan :hello\r\n", sender->sent[0].data.c_str());
}

// E2E Scenario B: Multi-Client Channel, Messaging, Operator & Mode Collaboration

TEST(IrcProtocolE2E, MultiClientChannelMessagingAndOperatorLifecycle)
{
	registerClient(4, "alice");
	registerClient(5, "bob");
	registerClient(6, "charlie");

	// alice creates #42Gyeongsan, configures topic and +itkl, then invites bob and charlie.
	proto->onMessage(4, "JOIN #42Gyeongsan");
	proto->onMessage(4, "TOPIC #42Gyeongsan :42 Project");
	proto->onMessage(4, "MODE #42Gyeongsan +itkl s3cr3t 3");
	proto->onMessage(4, "INVITE bob #42Gyeongsan");
	proto->onMessage(4, "INVITE charlie #42Gyeongsan");
	proto->onMessage(5, "JOIN #42Gyeongsan s3cr3t");
	proto->onMessage(6, "JOIN #42Gyeongsan s3cr3t");

	// alice promotes bob, bob kicks charlie, bob queries ban list (Irssi 368).
	proto->onMessage(4, "MODE #42Gyeongsan +o bob");
	sender->sent.clear();
	proto->onMessage(5, "KICK #42Gyeongsan charlie :out");
	UNSIGNED_LONGS_EQUAL(3, sender->sent.size());
	STRCMP_EQUAL(":bob!bob@localhost KICK #42Gyeongsan charlie :out\r\n", sender->sent[2].data.c_str());

	sender->sent.clear();
	proto->onMessage(5, "MODE #42Gyeongsan b");
	STRCMP_EQUAL(":irc.ft.42 368 bob #42Gyeongsan :End of channel ban list\r\n", sender->sent[0].data.c_str());

	// Demote bob and have last op alice PART: bob stays non-op (no auto-promotion).
	proto->onMessage(4, "MODE #42Gyeongsan -o bob");
	proto->onMessage(4, "PART #42Gyeongsan :bye");
	sender->sent.clear();
	proto->onMessage(5, "MODE #42Gyeongsan -i");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 482 bob #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());
}

// QUIT Trailing-Line Blocking & Idempotent Follow-Up onDisconnect (Registered & Pre-Reg)

TEST(IrcProtocolE2E, QuitBlocksTrailingLinesAndMakesFollowUpDisconnectIdempotent)
{
	registerClient(4, "alice");
	registerClient(5, "bob");

	proto->onMessage(4, "JOIN #a,#b,#solo");
	proto->onMessage(5, "JOIN #a,#b");
	sender->sent.clear();

	proto->onMessage(4, "QUIT :goodbye");
	// bob receives QUIT once (deduplicated across #a/#b); alice receives ERROR and close(4).
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	LONGS_EQUAL(5, sender->sent[0].fd);
	STRCMP_EQUAL(":alice!alice@localhost QUIT :goodbye\r\n", sender->sent[0].data.c_str());
	LONGS_EQUAL(4, sender->sent[1].fd);
	STRCMP_EQUAL("ERROR :Closing Link: localhost (goodbye)\r\n", sender->sent[1].data.c_str());
	UNSIGNED_LONGS_EQUAL(1, sender->closed.size());
	LONGS_EQUAL(4, sender->closed[0]);

	// Residual buffered lines on fd 4 after QUIT are completely dropped.
	sender->sent.clear();
	proto->onMessage(4, "PRIVMSG #a :zombie");
	proto->onMessage(4, "PING 123");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// Server calling onDisconnect(4) after flush-then-close emits nothing (no duplicate QUIT).
	proto->onDisconnect(4);
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// Pre-registration QUIT followed by onDisconnect is also idempotent.
	proto->onConnect(6, "10.0.0.2");
	proto->onMessage(6, "QUIT");
	sender->sent.clear();
	proto->onDisconnect(6);
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());
}

// Abrupt onDisconnect: Peer QUIT Propagation & Full Cleanup (Registered & Pre-Reg)

TEST(IrcProtocolE2E, AbruptDisconnectBroadcastsOnceToPeersAndReleasesAllResources)
{
	registerClient(4, "alice");
	registerClient(5, "bob");

	proto->onMessage(4, "JOIN #a,#b,#solo");
	proto->onMessage(5, "JOIN #a,#b,#vip");
	proto->onMessage(5, "MODE #vip +i");
	proto->onMessage(5, "INVITE alice #vip"); // pending invite without joining
	sender->sent.clear();
	sender->closed.clear();

	proto->onDisconnect(4);

	// bob receives QUIT :Connection closed exactly once; no ERROR or close(4) called.
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	LONGS_EQUAL(5, sender->sent[0].fd);
	STRCMP_EQUAL(":alice!alice@localhost QUIT :Connection closed\r\n", sender->sent[0].data.c_str());
	UNSIGNED_LONGS_EQUAL(0, sender->closed.size());

	// Pre-registration disconnect broadcasts nothing and frees the pending nickname.
	proto->onConnect(6, "localhost");
	proto->onMessage(6, "NICK temp");
	sender->sent.clear();
	proto->onDisconnect(6);
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	proto->onMessage(5, "NICK temp");
	CHECK_FALSE(hasNumeric(5, "433"));
}

// OS fd Reuse Safety: After QUIT, After onDisconnect, and Live fd Overwrite on onConnect

TEST(IrcProtocolE2E, ReusingSameFdStartsCleanAfterQuitDisconnectAndOverwriteConnect)
{
	registerClient(4, "alice", "old.host");
	registerClient(5, "bob");

	proto->onMessage(4, "JOIN #42Gyeongsan,#solo");
	proto->onMessage(5, "JOIN #42Gyeongsan,#vip");
	proto->onMessage(5, "MODE #vip +i");
	proto->onMessage(5, "INVITE alice #vip");

	// Cycle 1: QUIT -> immediate reuse of fd 4.
	proto->onMessage(4, "QUIT :gone");
	sender->sent.clear();
	sender->closed.clear();

	proto->onConnect(4, "new.host");
	// Must be unregistered (451).
	proto->onMessage(4, "JOIN #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 451 * :You have not registered\r\n", sender->sent[0].data.c_str());

	// Can reuse nick "alice", does NOT inherit #vip invite (473), and recreates #solo as @alice.
	completeRegistration(4, "alice");
	proto->onMessage(4, "JOIN #vip");
	STRCMP_EQUAL(":irc.ft.42 473 alice #vip :Cannot join channel (+i)\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	proto->onMessage(4, "JOIN #solo");
	STRCMP_EQUAL(":irc.ft.42 353 alice = #solo :@alice\r\n", sender->sent[1].data.c_str());

	// Cycle 2: abrupt onDisconnect -> immediate reuse of fd 4.
	proto->onMessage(5, "INVITE alice #vip");
	proto->onDisconnect(4);
	registerClient(4, "alice", "third.host");
	proto->onMessage(4, "JOIN #vip");
	STRCMP_EQUAL(":irc.ft.42 473 alice #vip :Cannot join channel (+i)\r\n", sender->sent[0].data.c_str());

	// Cycle 3: live fd 4 overwritten directly by onConnect -> notifies peers & clears old state.
	proto->onMessage(4, "JOIN #42Gyeongsan");
	proto->onMessage(5, "INVITE alice #vip");
	sender->sent.clear();

	proto->onConnect(4, "fourth.host");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	LONGS_EQUAL(5, sender->sent[0].fd);
	STRCMP_EQUAL(":alice!alice@third.host QUIT :Connection closed\r\n", sender->sent[0].data.c_str());

	completeRegistration(4, "alice");
	proto->onMessage(4, "JOIN #vip");
	STRCMP_EQUAL(":irc.ft.42 473 alice #vip :Cannot join channel (+i)\r\n", sender->sent[0].data.c_str());
}

/**
 * IrcProtocol — OOM Safety (Constructor Sweep & onMessage Isolation)
 */

TEST_GROUP(IrcProtocolOom)
{
	void	setup() {}
	void	teardown()
	{
		setCurrentNewAllocatorToDefault();
	}
};

TEST(IrcProtocolOom, ConstructorNeverLeaksAcrossAllAllocationPoints)
{
	StubClock	clock(1700000000, "Mon Nov 30 2026");
	std::string	password("secret");
	std::string	serverName("irc.ft.42");
	int			throwCount = 0;
	bool		succeeded = false;

	for (int failAfter = 0; failAfter < 200; ++failAfter) {
		FailingNewAllocator	failingAlloc(failAfter);
		IrcProtocol*		proto = NULL;

		try {
			ScopedNewAllocator	guard(&failingAlloc);
			proto = new IrcProtocol(password, clock, serverName);
		}
		catch (const std::bad_alloc&) {
			++throwCount;
		}

		if (proto != NULL) {
			delete proto;
			succeeded = true;
			break;
		}
	}
	CHECK_TRUE(throwCount > 0);
	CHECK_TRUE(succeeded);
}

TEST(IrcProtocolOom, OnMessageAbsorbsTransientOomWithoutLeakingOrCrashing)
{
	SpySender	sender;
	StubClock	clock(1700000000, "Mon Nov 30 2026");
	IrcProtocol	proto("secret", clock, "irc.ft.42");
	proto.setSender(&sender);

	proto.onConnect(4, "localhost");
	proto.onMessage(4, "PASS secret");
	proto.onMessage(4, "NICK alice");
	proto.onMessage(4, "USER alice 0 * :Alice");
	sender.sent.clear();

	std::string	joinLine("JOIN #42Gyeongsan");
	for (int failAfter = 0; failAfter < 15; ++failAfter) {
		FailingNewAllocator	failingAlloc(failAfter);
		ScopedNewAllocator	guard(&failingAlloc);
		proto.onMessage(4, joinLine);
	}

	// Protocol and client remain healthy after transient OOM.
	sender.sent.clear();
	proto.onMessage(4, "PING alive");
	UNSIGNED_LONGS_EQUAL(1, sender.sent.size());
	STRCMP_EQUAL(":irc.ft.42 PONG irc.ft.42 :alive\r\n", sender.sent[0].data.c_str());
}

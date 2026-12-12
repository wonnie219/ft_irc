#include "CppUTest/TestHarness.h"
#include "Channel.hpp"
#include "ChannelRegistry.hpp"
#include "Client.hpp"
#include "ClientRegistry.hpp"
#include "CommandContext.hpp"
#include "CommandDispatcher.hpp"
#include "FailingNewAllocator.hpp"
#include "Message.hpp"
#include "MessageParser.hpp"
#include "ModeCommand.hpp"
#include "ReplyBuilder.hpp"
#include "SpySender.hpp"
#include "StubClock.hpp"

TEST_GROUP(ModeCommand)
{
	ClientRegistry*		clients;
	ChannelRegistry*	channels;
	ReplyBuilder*		replyBuilder;
	SpySender*			sender;
	StubClock*			clock;
	CommandContext*		ctx;
	CommandDispatcher*	dispatcher;
	MessageParser		parser;

	void	setup()
	{
		clients = new ClientRegistry();
		channels = new ChannelRegistry();
		replyBuilder = new ReplyBuilder("irc.ft.42");
		sender = new SpySender();
		clock = new StubClock(1700000000, "Mon Nov 30 2026");
		ctx = new CommandContext(
			*clients, *replyBuilder, *sender, *clock,
			"irc.ft.42", "secret", clock->nowFormatted(), channels);
		dispatcher = new CommandDispatcher();
		dispatcher->registerCommand("MODE", new ModeCommand());
	}

	void	teardown()
	{
		delete dispatcher;
		delete ctx;
		delete clock;
		delete sender;
		delete replyBuilder;
		delete channels;
		delete clients;
	}

	void	execLine(Client& client, const std::string& line)
	{
		Message	msg;
		CHECK_TRUE(parser.parse(line, msg));
		dispatcher->dispatch(*ctx, client, msg);
	}

	Client&	createRegisteredClient(int fd, const std::string& nick)
	{
		Client&	c = clients->create(fd, "localhost");
		c.acceptPassword();
		clients->updateNick(c, nick);
		c.setUserInfo(nick, "Real Name");
		CHECK_TRUE(c.tryCompleteRegistration());
		return (c);
	}
};

// RFC 2812 3.1.5 — User MODE (Irssi Compatibility: 221 / 501 / 502 / 401)

TEST(ModeCommand, UserModeHandlesQueriesErrorsAndDeduplicatedUnknownFlag)
{
	Client&	guest = clients->create(4, "localhost");
	execLine(guest, "MODE alice");
	STRCMP_EQUAL(":irc.ft.42 451 * :You have not registered\r\n", sender->sent[0].data.c_str());

	Client&	alice = createRegisteredClient(5, "alice");
	Client&	bob = createRegisteredClient(6, "bob");
	Client&	pending = clients->create(7, "localhost");
	clients->updateNick(pending, "pending");
	(void)bob;

	sender->sent.clear();
	execLine(alice, "MODE");
	STRCMP_EQUAL(":irc.ft.42 461 alice MODE :Not enough parameters\r\n", sender->sent[0].data.c_str());

	// Unknown or unregistered nick -> 401.
	sender->sent.clear();
	execLine(alice, "MODE ghost");
	STRCMP_EQUAL(":irc.ft.42 401 alice ghost :No such nick/channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE pending");
	STRCMP_EQUAL(":irc.ft.42 401 alice pending :No such nick/channel\r\n", sender->sent[0].data.c_str());

	// Another registered user's mode (query or change) -> 502 takes precedence over 501.
	sender->sent.clear();
	execLine(alice, "MODE bob");
	STRCMP_EQUAL(":irc.ft.42 502 alice :Cannot change mode for other users\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE bob +i");
	STRCMP_EQUAL(":irc.ft.42 502 alice :Cannot change mode for other users\r\n", sender->sent[0].data.c_str());

	// Own query -> 221 with no stray colon; multiple unsupported flags -> single 501; bare "+" -> no-op.
	sender->sent.clear();
	execLine(alice, "MODE ALICE");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 221 alice +\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE alice +ix");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 501 alice :Unknown MODE flag\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE alice +");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());
}

// RFC 2812 3.2.3 — Channel MODE Query (324), Ban List (368) & Privileges (403 / 482)

TEST(ModeCommand, ChannelModeQueriesModesBanListAndEnforcesOperatorPrivilege)
{
	Client&	alice = createRegisteredClient(4, "alice");
	Client&	bob = createRegisteredClient(5, "bob");
	Client&	outsider = createRegisteredClient(6, "outsider");
	bool	created = false;

	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);
	chan.setInviteOnly(true);
	chan.setKey("s3cr3t");
	chan.setUserLimit(10);

	// Missing channel returns 403 even for `b` ban-list query.
	execLine(alice, "MODE #ghost");
	STRCMP_EQUAL(":irc.ft.42 403 alice #ghost :No such channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #ghost b");
	STRCMP_EQUAL(":irc.ft.42 403 alice #ghost :No such channel\r\n", sender->sent[0].data.c_str());

	// 324 RPL_CHANNELMODEIS reveals key to members and masks key as "*" for non-members.
	sender->sent.clear();
	execLine(bob, "MODE #42gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 324 bob #42Gyeongsan +ikl s3cr3t 10\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(outsider, "MODE #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 324 outsider #42Gyeongsan +ikl * 10\r\n", sender->sent[0].data.c_str());

	// Irssi `MODE #chan b` / `+b` returns 368 without requiring operator privileges.
	sender->sent.clear();
	execLine(bob, "MODE #42Gyeongsan b");
	STRCMP_EQUAL(":irc.ft.42 368 bob #42Gyeongsan :End of channel ban list\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(outsider, "MODE #42Gyeongsan +b");
	STRCMP_EQUAL(":irc.ft.42 368 outsider #42Gyeongsan :End of channel ban list\r\n", sender->sent[0].data.c_str());

	// Both non-op member and non-member receive 482 on mode modification.
	sender->sent.clear();
	execLine(bob, "MODE #42Gyeongsan +t");
	STRCMP_EQUAL(":irc.ft.42 482 bob #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(outsider, "MODE #42Gyeongsan +t");
	STRCMP_EQUAL(":irc.ft.42 482 outsider #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());
}

// RFC 2812 3.2.3 — Individual Mode Handlers (+i/+t/+k/+o/+l), Idempotency & Validation

TEST(ModeCommand, IndividualModeHandlersValidateInputsAndStayIdempotent)
{
	Client&	alice = createRegisteredClient(4, "alice");
	Client&	bob = createRegisteredClient(5, "bob");
	Client&	outsider = createRegisteredClient(6, "outsider");
	Client&	pending = clients->create(7, "localhost");
	clients->updateNick(pending, "pending");
	bool	created = false;

	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);
	(void)outsider;

	// +i / -i and +t / -t: state change broadcasts once; re-applying same state is a no-op.
	execLine(alice, "MODE #42Gyeongsan +i");
	CHECK_TRUE(chan.isInviteOnly());
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +i\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +i");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	execLine(alice, "MODE #42Gyeongsan +t");
	CHECK_TRUE(chan.isTopicRestricted());
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +t");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// +k / -k: set, 467 duplicate, invalid key ignored, bare -k, -k *, -k with space arg, unset no-op.
	execLine(alice, "MODE #42Gyeongsan +k s3cr3t");
	CHECK_TRUE(chan.hasKey());
	STRCMP_EQUAL("s3cr3t", chan.getKey().c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +k other");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 467 alice #42Gyeongsan :Channel key already set\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -k");
	CHECK_FALSE(chan.hasKey());
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan -k\r\n", sender->sent[0].data.c_str());

	// -k when no key is set consumes optional param and emits 0 broadcasts.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -k dummy");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	// -k with invalid/space-containing trailing sanitizes broadcast token to "*".
	execLine(alice, "MODE #42Gyeongsan +k s3cr3t");
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -k :foo bar");
	CHECK_FALSE(chan.hasKey());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan -k *\r\n", sender->sent[0].data.c_str());

	// +o / -o: grant, idempotent re-grant, revoke, idempotent re-revoke, 401 & 441.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o bob");
	CHECK_TRUE(chan.isOperator(bob.getFd()));
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +o bob\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o bob");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	execLine(alice, "MODE #42Gyeongsan -o bob");
	CHECK_FALSE(chan.isOperator(bob.getFd()));
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -o bob");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o ghost");
	STRCMP_EQUAL(":irc.ft.42 401 alice ghost :No such nick/channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o pending");
	STRCMP_EQUAL(":irc.ft.42 401 alice pending :No such nick/channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o outsider");
	STRCMP_EQUAL(":irc.ft.42 441 alice outsider #42Gyeongsan :They aren't on that channel\r\n", sender->sent[0].data.c_str());

	// +l / -l: strict positive decimal parsing, idempotency & rejection of bad/overflow values.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +l 0");
	execLine(alice, "MODE #42Gyeongsan +l -5");
	execLine(alice, "MODE #42Gyeongsan +l 10abc");
	execLine(alice, "MODE #42Gyeongsan +l 99999999999999999999999999");
	CHECK_FALSE(chan.hasUserLimit());
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	execLine(alice, "MODE #42Gyeongsan +l 005");
	UNSIGNED_LONGS_EQUAL(5, chan.getUserLimit());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +l 5\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +l 5");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());

	execLine(alice, "MODE #42Gyeongsan -l");
	CHECK_FALSE(chan.hasUserLimit());
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -l");
	UNSIGNED_LONGS_EQUAL(0, sender->sent.size());
}

// RFC 2812 3.2.3 — Compound Flags, Parameter Alignment & Edge Parsing

TEST(ModeCommand, CompoundFlagsPreserveParamAlignmentAndCollapseBroadcast)
{
	Client&	alice = createRegisteredClient(4, "alice");
	Client&	bob = createRegisteredClient(5, "bob");
	bool	created = false;

	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);

	// 1) Compound +itkl produces a single collapsed broadcast.
	execLine(alice, "MODE #42Gyeongsan +itkl s3cr3t 10");
	CHECK_TRUE(chan.isInviteOnly());
	CHECK_TRUE(chan.isTopicRestricted());
	STRCMP_EQUAL("s3cr3t", chan.getKey().c_str());
	UNSIGNED_LONGS_EQUAL(10, chan.getUserLimit());
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +itkl s3cr3t 10\r\n", sender->sent[0].data.c_str());

	// 2) Duplicate +k emits 467 yet still consumes its param so +l 20 aligns properly.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +kl newkey 20");
	UNSIGNED_LONGS_EQUAL(20, chan.getUserLimit());
	UNSIGNED_LONGS_EQUAL(3, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 467 alice #42Gyeongsan :Channel key already set\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +l 20\r\n", sender->sent[1].data.c_str());

	// 3) -k+o consumes optional key param and applies +o bob cleanly.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan -k+o s3cr3t bob");
	CHECK_FALSE(chan.hasKey());
	CHECK_TRUE(chan.isOperator(bob.getFd()));
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan -k+o s3cr3t bob\r\n", sender->sent[0].data.c_str());

	// 4) Invalid +k (24 chars > RFC max 23) is silently ignored while +l 30 still applies.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +kl 123456789012345678901234 30");
	CHECK_FALSE(chan.hasKey());
	UNSIGNED_LONGS_EQUAL(30, chan.getUserLimit());
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +l 30\r\n", sender->sent[0].data.c_str());

	// 5) Unknown flag +x emits 472 while remaining -l-o bob applies in one broadcast.
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +x-lo bob");
	CHECK_FALSE(chan.hasUserLimit());
	CHECK_FALSE(chan.isOperator(bob.getFd()));
	UNSIGNED_LONGS_EQUAL(3, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 472 alice x :is unknown mode char to me\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan -lo bob\r\n", sender->sent[1].data.c_str());

	// 6) Signless flag, consecutive signs (`+-i`), `+b <mask>` (472), and missing required param (461).
	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +-i");
	CHECK_FALSE(chan.isInviteOnly());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan -i\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan i");
	CHECK_TRUE(chan.isInviteOnly());
	STRCMP_EQUAL(":alice!alice@localhost MODE #42Gyeongsan +i\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +b *!*@*");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 472 alice b :is unknown mode char to me\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "MODE #42Gyeongsan +o");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 461 alice MODE :Not enough parameters\r\n", sender->sent[0].data.c_str());
}

/**
 * ModeCommand — OOM Safety (Constructor Rollback & Destructor RAII)
 */

TEST_GROUP(ModeCommandOom)
{
	void	setup() {}
	void	teardown()
	{
		setCurrentNewAllocatorToDefault();
	}
};

TEST(ModeCommandOom, ConstructorNeverLeaksHandlersAtAnyOomPoint)
{
	int		throwCount = 0;
	bool	succeeded = false;

	for (int failAfter = 0; failAfter < 30; ++failAfter) {
		FailingNewAllocator	failingAlloc(failAfter);
		ModeCommand*		cmd = NULL;

		try {
			ScopedNewAllocator	guard(&failingAlloc);
			cmd = new ModeCommand();
		}
		catch (const std::bad_alloc&) {
			++throwCount;
		}

		if (cmd != NULL) {
			delete cmd;
			succeeded = true;
			break;
		}
	}
	CHECK_TRUE(throwCount > 0);
	CHECK_TRUE(succeeded);
}

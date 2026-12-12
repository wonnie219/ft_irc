#include "CppUTest/TestHarness.h"
#include "Channel.hpp"
#include "ChannelRegistry.hpp"
#include "Client.hpp"
#include "ClientRegistry.hpp"
#include "CommandContext.hpp"
#include "CommandDispatcher.hpp"
#include "Message.hpp"
#include "MessageParser.hpp"
#include "OperatorCommands.hpp"
#include "ReplyBuilder.hpp"
#include "SpySender.hpp"
#include "StubClock.hpp"

TEST_GROUP(OperatorCommands)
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
		dispatcher->registerCommand("TOPIC", new TopicCommand());
		dispatcher->registerCommand("INVITE", new InviteCommand());
		dispatcher->registerCommand("KICK", new KickCommand());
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

// RFC 2812 3.2.4 — TOPIC Errors & Query (331 / 332)

TEST(OperatorCommands, TopicHandlesErrorsAndQueriesTopicState)
{
	Client&	guest = clients->create(4, "localhost");
	execLine(guest, "TOPIC #42Gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 451 * :You have not registered\r\n", sender->sent[0].data.c_str());

	Client&	alice = createRegisteredClient(5, "alice");
	Client&	outsider = createRegisteredClient(6, "outsider");
	bool	created = false;
	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);

	sender->sent.clear();
	execLine(alice, "TOPIC");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 461 alice TOPIC :Not enough parameters\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "TOPIC #ghost");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 403 alice #ghost :No such channel\r\n", sender->sent[0].data.c_str());

	// Non-member querying topic receives 442 ERR_NOTONCHANNEL.
	sender->sent.clear();
	execLine(outsider, "TOPIC #42gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 442 outsider #42Gyeongsan :You're not on that channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "TOPIC #42gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 331 alice #42Gyeongsan :No topic is set\r\n", sender->sent[0].data.c_str());

	chan.setTopic("Hello 42", alice.getPrefix(), 1700000000);
	sender->sent.clear();
	execLine(alice, "TOPIC #42Gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 332 alice #42Gyeongsan :Hello 42\r\n", sender->sent[0].data.c_str());
}

TEST(OperatorCommands, TopicModificationEnforcesTopicRestrictedAndRecordsClockMetadata)
{
	Client&	alice = createRegisteredClient(4, "alice");
	Client&	bob = createRegisteredClient(5, "bob");
	bool	created = false;
	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);

	// Without +t, regular members may change the topic.
	execLine(bob, "TOPIC #42gyeongsan :Open topic");
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	LONGS_EQUAL(4, sender->sent[0].fd);
	STRCMP_EQUAL(":bob!bob@localhost TOPIC #42Gyeongsan :Open topic\r\n", sender->sent[0].data.c_str());
	LONGS_EQUAL(5, sender->sent[1].fd);
	STRCMP_EQUAL(":bob!bob@localhost TOPIC #42Gyeongsan :Open topic\r\n", sender->sent[1].data.c_str());
	STRCMP_EQUAL("bob!bob@localhost", chan.getTopicSetter().c_str());
	LONGS_EQUAL(1700000000, chan.getTopicSetAt());

	// With +t, regular members receive 482 while operators succeed.
	chan.setTopicRestricted(true);
	sender->sent.clear();
	execLine(bob, "TOPIC #42Gyeongsan :Blocked");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 482 bob #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL("Open topic", chan.getTopic().c_str());

	// Clearing topic via empty trailing broadcasts explicit `:` and restores 331.
	sender->sent.clear();
	execLine(alice, "TOPIC #42Gyeongsan :");
	CHECK_FALSE(chan.hasTopic());
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost TOPIC #42Gyeongsan :\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL(":alice!alice@localhost TOPIC #42Gyeongsan :\r\n", sender->sent[1].data.c_str());
	LONGS_EQUAL(4, sender->sent[0].fd);
	LONGS_EQUAL(5, sender->sent[1].fd);

	sender->sent.clear();
	execLine(alice, "TOPIC #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 331 alice #42Gyeongsan :No topic is set\r\n", sender->sent[0].data.c_str());
}

// RFC 2812 3.2.7 — INVITE Errors & 341 RPL_INVITING + Target Notification

TEST(OperatorCommands, InviteValidatesPreconditionsAndNotifiesTarget)
{
	Client&	guest = clients->create(4, "localhost");
	execLine(guest, "INVITE bob #42Gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 451 * :You have not registered\r\n", sender->sent[0].data.c_str());

	Client&	alice = createRegisteredClient(5, "alice");
	Client&	bob = createRegisteredClient(6, "bob");
	Client&	charlie = createRegisteredClient(7, "charlie");
	Client&	pending = clients->create(8, "localhost");
	clients->updateNick(pending, "pending");

	bool		created = false;
	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);

	sender->sent.clear();
	execLine(alice, "INVITE bob");
	STRCMP_EQUAL(":irc.ft.42 461 alice INVITE :Not enough parameters\r\n", sender->sent[0].data.c_str());

	// Unknown or unregistered target -> 401.
	sender->sent.clear();
	execLine(alice, "INVITE ghost #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 401 alice ghost :No such nick/channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "INVITE pending #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 401 alice pending :No such nick/channel\r\n", sender->sent[0].data.c_str());

	// Missing channel -> 403; actor not on channel -> 442; target already on channel -> 443.
	sender->sent.clear();
	execLine(alice, "INVITE charlie #ghost");
	STRCMP_EQUAL(":irc.ft.42 403 alice #ghost :No such channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(charlie, "INVITE bob #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 442 charlie #42Gyeongsan :You're not on that channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "INVITE bob #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 443 alice bob #42Gyeongsan :is already on channel\r\n", sender->sent[0].data.c_str());

	// Without +i, regular member bob can invite charlie.
	sender->sent.clear();
	execLine(bob, "INVITE charlie #42gyeongsan");
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	LONGS_EQUAL(6, sender->sent[0].fd);
	STRCMP_EQUAL(":irc.ft.42 341 bob charlie #42Gyeongsan\r\n", sender->sent[0].data.c_str());
	LONGS_EQUAL(7, sender->sent[1].fd);
	STRCMP_EQUAL(":bob!bob@localhost INVITE charlie #42Gyeongsan\r\n", sender->sent[1].data.c_str());

	// Under +i, non-op receives 482 while op succeeds and grants join eligibility.
	chan.removeInvite(charlie.getFd());
	chan.setInviteOnly(true);
	CHECK_TRUE(chan.isOperator(5));
	CHECK_FALSE(chan.isOperator(6));

	sender->sent.clear();
	execLine(bob, "INVITE charlie #42Gyeongsan");
	UNSIGNED_LONGS_EQUAL(1, sender->sent.size());
	STRCMP_EQUAL(":irc.ft.42 482 bob #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "INVITE charlie #42Gyeongsan");
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	LONGS_EQUAL(5, sender->sent[0].fd);
	STRCMP_EQUAL(":irc.ft.42 341 alice charlie #42Gyeongsan\r\n", sender->sent[0].data.c_str());
	LONGS_EQUAL(7, sender->sent[1].fd);
	STRCMP_EQUAL(":alice!alice@localhost INVITE charlie #42Gyeongsan\r\n", sender->sent[1].data.c_str());
	int	err = 0;
	CHECK_TRUE(chan.canJoin(charlie.getFd(), "", err));
	CHECK_FALSE(chan.canJoin(pending.getFd(), "", err));
}

// RFC 2812 3.2.8 — KICK Errors, Multi-Target Order & Self-Kick Safety

TEST(OperatorCommands, KickValidatesErrorsAndHandlesDefaultAndExplicitComments)
{
	Client&	guest = clients->create(4, "localhost");
	execLine(guest, "KICK #42Gyeongsan bob");
	STRCMP_EQUAL(":irc.ft.42 451 * :You have not registered\r\n", sender->sent[0].data.c_str());

	Client&	alice = createRegisteredClient(5, "alice");
	Client&	bob = createRegisteredClient(6, "bob");
	Client&	charlie = createRegisteredClient(7, "charlie");
	Client&	pending = clients->create(8, "localhost");
	clients->updateNick(pending, "pending");

	bool		created = false;
	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);

	// Missing param & mismatched channel/user counts -> 461.
	sender->sent.clear();
	execLine(alice, "KICK #42Gyeongsan");
	STRCMP_EQUAL(":irc.ft.42 461 alice KICK :Not enough parameters\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "KICK #a,#b bob");
	STRCMP_EQUAL(":irc.ft.42 461 alice KICK :Not enough parameters\r\n", sender->sent[0].data.c_str());

	// 403 / 442 / 482 / 441 (non-member & unregistered nick, `<nick> <channel>` order).
	sender->sent.clear();
	execLine(alice, "KICK #ghost bob");
	STRCMP_EQUAL(":irc.ft.42 403 alice #ghost :No such channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(charlie, "KICK #42Gyeongsan bob");
	STRCMP_EQUAL(":irc.ft.42 442 charlie #42Gyeongsan :You're not on that channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(bob, "KICK #42Gyeongsan alice");
	STRCMP_EQUAL(":irc.ft.42 482 bob #42Gyeongsan :You're not channel operator\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "KICK #42Gyeongsan charlie");
	STRCMP_EQUAL(":irc.ft.42 441 alice charlie #42Gyeongsan :They aren't on that channel\r\n", sender->sent[0].data.c_str());

	sender->sent.clear();
	execLine(alice, "KICK #42Gyeongsan pending");
	STRCMP_EQUAL(":irc.ft.42 441 alice pending #42Gyeongsan :They aren't on that channel\r\n", sender->sent[0].data.c_str());

	// Omitted comment & empty trailing `:` both default to kicker's nickname.
	chan.setOperator(bob.getFd(), true);
	chan.setInviteOnly(true);
	sender->sent.clear();
	execLine(alice, "KICK #42Gyeongsan bob :");
	UNSIGNED_LONGS_EQUAL(2, sender->sent.size());
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan bob :alice\r\n", sender->sent[0].data.c_str());
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan bob :alice\r\n", sender->sent[1].data.c_str());
	CHECK_FALSE(chan.isMember(bob.getFd()));
	CHECK_FALSE(chan.isOperator(bob.getFd()));
	int	err = 0;
	CHECK_FALSE(chan.canJoin(bob.getFd(), "", err));
}

TEST(OperatorCommands, KickMultiTargetBroadcastsPerUserInOrderAndHandlesSelfKickSafely)
{
	Client&	alice = createRegisteredClient(4, "alice");
	Client&	bob = createRegisteredClient(5, "bob");
	Client&	charlie = createRegisteredClient(6, "charlie");
	bool	created = false;

	Channel&	chan = channels->getOrCreate("#42Gyeongsan", alice, created);
	chan.addMember(bob.getFd(), false);
	chan.addMember(charlie.getFd(), false);

	// 1 channel + 2 users: bob is broadcast & removed first (receives 1 line);
	// alice & charlie receive both lines.
	execLine(alice, "KICK #42Gyeongsan bob,charlie :cleanup");
	UNSIGNED_LONGS_EQUAL(5, sender->sent.size());
	LONGS_EQUAL(4, sender->sent[0].fd);
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan bob :cleanup\r\n", sender->sent[0].data.c_str());
	LONGS_EQUAL(5, sender->sent[1].fd);
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan bob :cleanup\r\n", sender->sent[1].data.c_str());
	LONGS_EQUAL(6, sender->sent[2].fd);
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan bob :cleanup\r\n", sender->sent[2].data.c_str());
	LONGS_EQUAL(4, sender->sent[3].fd);
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan charlie :cleanup\r\n", sender->sent[3].data.c_str());
	LONGS_EQUAL(6, sender->sent[4].fd);
	STRCMP_EQUAL(":alice!alice@localhost KICK #42Gyeongsan charlie :cleanup\r\n", sender->sent[4].data.c_str());

	// N:N paired kick across two channels.
	Channel&	chA = channels->getOrCreate("#a", alice, created);
	Channel&	chB = channels->getOrCreate("#b", alice, created);
	chA.addMember(bob.getFd(), false);
	chB.addMember(charlie.getFd(), false);
	sender->sent.clear();
	CHECK_TRUE(chA.isMember(bob.getFd()));
	CHECK_TRUE(chB.isMember(charlie.getFd()));
	
	execLine(alice, "KICK #a,#b bob,charlie");
	CHECK_FALSE(chA.isMember(bob.getFd()));
	CHECK_FALSE(chB.isMember(charlie.getFd()));

	// Multi-kick with self first: alice loses membership before 2nd target (442, no UAF).
	chan.addMember(bob.getFd(), false);
	sender->sent.clear();
	execLine(alice, "KICK #42Gyeongsan alice,bob :self first");
	CHECK_FALSE(chan.isMember(alice.getFd()));
	CHECK_TRUE(chan.isMember(bob.getFd()));
	LONGS_EQUAL(4, sender->sent[0].fd);
	LONGS_EQUAL(5, sender->sent[1].fd);
	LONGS_EQUAL(4, sender->sent.back().fd);
	STRCMP_EQUAL(
		":alice!alice@localhost KICK #42Gyeongsan alice :self first\r\n", 
		sender->sent[0].data.c_str());
	STRCMP_EQUAL(
		":alice!alice@localhost KICK #42Gyeongsan alice :self first\r\n", 
		sender->sent[1].data.c_str());
	STRCMP_EQUAL(
		":irc.ft.42 442 alice #42Gyeongsan :You're not on that channel\r\n",
		sender->sent.back().data.c_str());

	// Last member self-kick deletes empty channel cleanly.
	sender->sent.clear();
	execLine(alice, "KICK #a alice");
	POINTERS_EQUAL(NULL, channels->find("#a"));
}

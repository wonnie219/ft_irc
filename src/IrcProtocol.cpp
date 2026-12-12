#include "IrcProtocol.hpp"
#include <new>
#include <vector>
#include "ChannelCommands.hpp"
#include "Client.hpp"
#include "CommandContext.hpp"
#include "ConnectionCommands.hpp"
#include "IClock.hpp"
#include "Message.hpp"
#include "MessagingCommands.hpp"
#include "ModeCommand.hpp"
#include "OperatorCommands.hpp"

/* ------------------------------------------------------------------------- */
//	OOM-Safe Command Registration Helper
/* ------------------------------------------------------------------------- */

// Construct command name before `new CmdT()` so C++98 unspecified argument
// evaluation order cannot leak a raw pointer if std::string throws std::bad_alloc.
template <typename CmdT>
static void	registerOwned(CommandDispatcher& dispatcher, const char* name)
{
	std::string	key(name);

	dispatcher.registerCommand(key, new CmdT());
}

/* ------------------------------------------------------------------------- */
//	IrcProtocol
/* ------------------------------------------------------------------------- */

IrcProtocol::IrcProtocol(const std::string& password,
						 IClock& clock,
						 const std::string& serverName)
	: _serverName(serverName),
	  _password(password),
	  _createdAt(clock.nowFormatted()),
	  _sender(NULL),
	  _clock(clock),
	  _parser(),
	  _replyBuilder(serverName),
	  _clients(),
	  _channels(),
	  _dispatcher()
{
	this->registerCommands();
}

IrcProtocol::~IrcProtocol(void)
{
}

void	IrcProtocol::registerCommands(void)
{
	registerOwned<PassCommand>(this->_dispatcher, "PASS");
	registerOwned<NickCommand>(this->_dispatcher, "NICK");
	registerOwned<UserCommand>(this->_dispatcher, "USER");
	registerOwned<CapCommand>(this->_dispatcher, "CAP");
	registerOwned<QuitCommand>(this->_dispatcher, "QUIT");
	registerOwned<PingCommand>(this->_dispatcher, "PING");
	registerOwned<PongCommand>(this->_dispatcher, "PONG");
	registerOwned<JoinCommand>(this->_dispatcher, "JOIN");
	registerOwned<PartCommand>(this->_dispatcher, "PART");
	registerOwned<NamesCommand>(this->_dispatcher, "NAMES");
	registerOwned<PrivmsgCommand>(this->_dispatcher, "PRIVMSG");
	registerOwned<NoticeCommand>(this->_dispatcher, "NOTICE");
	registerOwned<TopicCommand>(this->_dispatcher, "TOPIC");
	registerOwned<InviteCommand>(this->_dispatcher, "INVITE");
	registerOwned<KickCommand>(this->_dispatcher, "KICK");
	registerOwned<ModeCommand>(this->_dispatcher, "MODE");
}

void	IrcProtocol::setSender(ISender* sender)
{
	this->_sender = sender;
}

void	IrcProtocol::onConnect(int fd, const std::string& host)
{
	// Defensive guard in case an OS fd is reused without a preceding onDisconnect().
	if (this->_clients.findByFd(fd) != NULL)
		this->onDisconnect(fd);

	std::string	effectiveHost = host.empty() ? "localhost" : host;
	this->_clients.create(fd, effectiveHost);
}

void	IrcProtocol::onMessage(int fd, const std::string& line)
{
	if (this->_sender == NULL)
		return ;

	Client*	client = this->_clients.findByFd(fd);
	if (client == NULL)
		return ;

	try {
		Message	msg;
		if (!this->_parser.parse(line, msg))
			return ;

		// Stack-allocated per message so CommandContext holds a valid ISender&
		// even when setSender() is wired after IrcProtocol construction.
		CommandContext	ctx(this->_clients, this->_replyBuilder, *this->_sender,
							this->_clock, this->_serverName, this->_password,
							this->_createdAt, &this->_channels);
		this->_dispatcher.dispatch(ctx, *client, msg);
	}
	catch (const std::bad_alloc&) {
		// Isolate transient OOM to this line so the server remains alive without leaking.
	}
}

void	IrcProtocol::onDisconnect(int fd)
{
	Client*	client = this->_clients.findByFd(fd);
	if (client == NULL)
		return ;

	if (client->isRegistered() && this->_sender != NULL) {
		try {
			CommandContext				ctx(this->_clients, this->_replyBuilder, *this->_sender,
											this->_clock, this->_serverName, this->_password,
											this->_createdAt, &this->_channels);
			std::vector<std::string>	noParams;
			ctx.broadcastPeers(
				*client,
				this->_replyBuilder.buildEvent(
					client->getPrefix(), "QUIT", noParams, "Connection closed"),
				false);
		}
		catch (const std::bad_alloc&) {
			// Ensure channel and client cleanup still run even if notification OOMs.
		}
	}

	this->_channels.removeClientFromAll(fd);
	this->_clients.remove(fd);
}

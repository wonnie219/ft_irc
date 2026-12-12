#ifndef IRCPROTOCOL_HPP
# define IRCPROTOCOL_HPP

# include <string>
# include "ChannelRegistry.hpp"
# include "ClientRegistry.hpp"
# include "CommandDispatcher.hpp"
# include "IProtocol.hpp"
# include "MessageParser.hpp"
# include "ReplyBuilder.hpp"

class IClock;
class ISender;

class IrcProtocol : public IProtocol
{
private:
	std::string			_serverName;
	std::string			_password;
	std::string			_createdAt;
	ISender*			_sender;
	IClock&				_clock;
	MessageParser		_parser;
	ReplyBuilder		_replyBuilder;
	ClientRegistry		_clients;
	ChannelRegistry		_channels;
	CommandDispatcher	_dispatcher;

	IrcProtocol(const IrcProtocol&);
	IrcProtocol&	operator=(const IrcProtocol&);

	void	registerCommands(void);

public:
	IrcProtocol(const std::string& password,
				IClock& clock,
				const std::string& serverName = "irc.ft.42");
	virtual ~IrcProtocol(void);

	virtual void	setSender(ISender* sender);
	virtual void	onConnect(int fd, const std::string& host);
	virtual void	onMessage(int fd, const std::string& line);
	virtual void	onDisconnect(int fd);
};

#endif /* IRCPROTOCOL_HPP */

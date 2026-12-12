#ifndef MODECOMMAND_HPP
# define MODECOMMAND_HPP

# include <map>
# include "ACommand.hpp"

class Channel;
class IModeHandler;

class ModeCommand : public ACommand
{
private:
	std::map<char, IModeHandler*>	_handlers;

	ModeCommand(const ModeCommand&);
	ModeCommand&	operator=(const ModeCommand&);

	void	registerHandler(char flag, IModeHandler* handler);
	void	clearHandlers(void);
	void	executeUserMode(CommandContext& ctx,
							const Client& client,
							const Message& msg) const;
	void	executeChannelMode(CommandContext& ctx,
							   const Client& client,
							   const Message& msg) const;
	void	applyChannelModeChanges(CommandContext& ctx,
									Channel& chan,
									const Client& client,
									const Message& msg) const;

public:
	ModeCommand(void);
	virtual ~ModeCommand(void);

	virtual bool		requiresRegistration(void) const;
	virtual std::size_t	minParams(void) const;
	virtual void		execute(CommandContext& ctx, Client& client, const Message& msg);
};

#endif /* MODECOMMAND_HPP */

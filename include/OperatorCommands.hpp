#ifndef OPERATORCOMMANDS_HPP
# define OPERATORCOMMANDS_HPP

# include "ACommand.hpp"

class TopicCommand : public ACommand
{
public:
	virtual bool		requiresRegistration(void) const;
	virtual std::size_t	minParams(void) const;
	virtual void		execute(CommandContext& ctx, Client& client, const Message& msg);
};

class InviteCommand : public ACommand
{
public:
	virtual bool		requiresRegistration(void) const;
	virtual std::size_t	minParams(void) const;
	virtual void		execute(CommandContext& ctx, Client& client, const Message& msg);
};

class KickCommand : public ACommand
{
public:
	virtual bool		requiresRegistration(void) const;
	virtual std::size_t	minParams(void) const;
	virtual void		execute(CommandContext& ctx, Client& client, const Message& msg);
};

#endif /* OPERATORCOMMANDS_HPP */

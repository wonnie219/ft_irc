#ifndef IMODEHANDLER_HPP
# define IMODEHANDLER_HPP

# include <string>

class Channel;
class Client;
class CommandContext;

class IModeHandler
{
public:
	virtual ~IModeHandler(void) {}

	virtual bool	needsParam(bool adding) const = 0;
	virtual bool	acceptsOptionalParam(bool adding) const = 0;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied) = 0;
};

#endif /* IMODEHANDLER_HPP */

#ifndef MODEHANDLERS_HPP
# define MODEHANDLERS_HPP

# include "IModeHandler.hpp"

class InviteModeHandler : public IModeHandler
{
public:
	virtual bool	needsParam(bool adding) const;
	virtual bool	acceptsOptionalParam(bool adding) const;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied);
};

class TopicModeHandler : public IModeHandler
{
public:
	virtual bool	needsParam(bool adding) const;
	virtual bool	acceptsOptionalParam(bool adding) const;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied);
};

class KeyModeHandler : public IModeHandler
{
public:
	virtual bool	needsParam(bool adding) const;
	virtual bool	acceptsOptionalParam(bool adding) const;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied);
};

class OperatorModeHandler : public IModeHandler
{
public:
	virtual bool	needsParam(bool adding) const;
	virtual bool	acceptsOptionalParam(bool adding) const;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied);
};

class LimitModeHandler : public IModeHandler
{
public:
	virtual bool	needsParam(bool adding) const;
	virtual bool	acceptsOptionalParam(bool adding) const;
	virtual bool	apply(CommandContext& ctx,
						  Channel& chan,
						  const Client& actor,
						  bool adding,
						  const std::string& param,
						  std::string& outApplied);
};

#endif /* MODEHANDLERS_HPP */

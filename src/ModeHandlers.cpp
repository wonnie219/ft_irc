#include "ModeHandlers.hpp"
#include <cstddef>
#include <limits>
#include <string>
#include <vector>
#include "Channel.hpp"
#include "Client.hpp"
#include "ClientRegistry.hpp"
#include "CommandContext.hpp"
#include "IrcCaseMapping.hpp"
#include "NumericCode.hpp"

/* ------------------------------------------------------------------------- */
//	Limit Parsing & Formatting Helpers
/* ------------------------------------------------------------------------- */

static bool	parsePositiveLimit(const std::string& str, std::size_t& outLimit)
{
	if (str.empty())
		return (false);

	std::size_t			value = 0;
	const std::size_t	maxVal = std::numeric_limits<std::size_t>::max();

	for (std::size_t i = 0; i < str.size(); ++i) {
		char	c = str[i];
		if (c < '0' || c > '9')
			return (false);

		std::size_t	digit = static_cast<std::size_t>(c - '0');
		if (value > (maxVal - digit) / 10)
			return (false);
		value = value * 10 + digit;
	}
	if (value == 0)
		return (false);
	outLimit = value;
	return (true);
}

static std::string	formatSize(std::size_t value)
{
	if (value == 0)
		return ("0");

	std::string	digits;
	while (value > 0) {
		digits.push_back(static_cast<char>('0' + (value % 10)));
		value /= 10;
	}

	std::string	reversed;
	reversed.reserve(digits.size());
	for (std::string::reverse_iterator it = digits.rbegin();
		 it != digits.rend(); ++it)
	{
		reversed.push_back(*it);
	}
	return (reversed);
}

/* ------------------------------------------------------------------------- */
//	InviteModeHandler (+i / -i)
/* ------------------------------------------------------------------------- */

bool	InviteModeHandler::needsParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	InviteModeHandler::acceptsOptionalParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	InviteModeHandler::apply(CommandContext& ctx,
								 Channel& chan,
								 const Client& actor,
								 bool adding,
								 const std::string& param,
								 std::string& outApplied)
{
	(void)ctx;
	(void)actor;
	(void)param;

	if (chan.isInviteOnly() == adding)
		return (false);
	chan.setInviteOnly(adding);
	outApplied.clear();
	return (true);
}

/* ------------------------------------------------------------------------- */
//	TopicModeHandler (+t / -t)
/* ------------------------------------------------------------------------- */

bool	TopicModeHandler::needsParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	TopicModeHandler::acceptsOptionalParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	TopicModeHandler::apply(CommandContext& ctx,
								Channel& chan,
								const Client& actor,
								bool adding,
								const std::string& param,
								std::string& outApplied)
{
	(void)ctx;
	(void)actor;
	(void)param;

	if (chan.isTopicRestricted() == adding)
		return (false);
	chan.setTopicRestricted(adding);
	outApplied.clear();
	return (true);
}

/* ------------------------------------------------------------------------- */
//	KeyModeHandler (+k / -k)
/* ------------------------------------------------------------------------- */

bool	KeyModeHandler::needsParam(bool adding) const
{
	return (adding);
}

// Allow bare `MODE #ch -k` (nc) while also consuming an argument when present
// (e.g. Irssi `MODE #ch -k *` or compound `MODE #ch -ko key bob`).
bool	KeyModeHandler::acceptsOptionalParam(bool adding) const
{
	return (!adding);
}

bool	KeyModeHandler::apply(CommandContext& ctx,
							  Channel& chan,
							  const Client& actor,
							  bool adding,
							  const std::string& param,
							  std::string& outApplied)
{
	if (adding) {
		if (chan.hasKey()) {
			std::vector<std::string>	params(1, chan.getName());
			ctx.sendNumeric(actor, ERR_KEYSET, params, "Channel key already set");
			return (false);
		}
		// RFC 2812 defines no dedicated numeric for malformed +k key; ignore silently.
		if (!IrcCaseMapping::isValidKey(param))
			return (false);
		chan.setKey(param);
		outApplied = param;
		return (true);
	}

	if (!chan.hasKey())
		return (false);
	chan.clearKey();
	if (param.empty())
		outApplied.clear();
	else if (IrcCaseMapping::isValidKey(param))
		outApplied = param;
	else
		outApplied = "*";
	return (true);
}

/* ------------------------------------------------------------------------- */
//	OperatorModeHandler (+o / -o)
/* ------------------------------------------------------------------------- */

bool	OperatorModeHandler::needsParam(bool adding) const
{
	(void)adding;
	return (true);
}

bool	OperatorModeHandler::acceptsOptionalParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	OperatorModeHandler::apply(CommandContext& ctx,
								   Channel& chan,
								   const Client& actor,
								   bool adding,
								   const std::string& param,
								   std::string& outApplied)
{
	Client*	target = ctx.clients.findByNick(param);
	if (target == NULL || !target->isRegistered()) {
		std::vector<std::string>	params(1, param);
		ctx.sendNumeric(actor, ERR_NOSUCHNICK, params, "No such nick/channel");
		return (false);
	}
	if (!chan.isMember(target->getFd())) {
		std::vector<std::string>	params;
		params.reserve(2);
		params.push_back(target->getNickname());
		params.push_back(chan.getName());
		ctx.sendNumeric(actor, ERR_USERNOTINCHANNEL, params, "They aren't on that channel");
		return (false);
	}
	if (chan.isOperator(target->getFd()) == adding)
		return (false);

	chan.setOperator(target->getFd(), adding);
	outApplied = target->getNickname();
	return (true);
}

/* ------------------------------------------------------------------------- */
//	LimitModeHandler (+l / -l)
/* ------------------------------------------------------------------------- */

bool	LimitModeHandler::needsParam(bool adding) const
{
	return (adding);
}

bool	LimitModeHandler::acceptsOptionalParam(bool adding) const
{
	(void)adding;
	return (false);
}

bool	LimitModeHandler::apply(CommandContext& ctx,
								Channel& chan,
								const Client& actor,
								bool adding,
								const std::string& param,
								std::string& outApplied)
{
	(void)ctx;
	(void)actor;

	if (adding) {
		std::size_t	limit = 0;
		if (!parsePositiveLimit(param, limit))
			return (false);
		if (chan.getUserLimit() == limit)
			return (false);
		chan.setUserLimit(limit);
		outApplied = formatSize(limit);
		return (true);
	}

	if (!chan.hasUserLimit())
		return (false);
	chan.clearUserLimit();
	outApplied.clear();
	return (true);
}

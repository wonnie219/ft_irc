#include "OperatorCommands.hpp"
#include <string>
#include <vector>
#include "Channel.hpp"
#include "ChannelRegistry.hpp"
#include "Client.hpp"
#include "ClientRegistry.hpp"
#include "CommandContext.hpp"
#include "IClock.hpp"
#include "ISender.hpp"
#include "Message.hpp"
#include "NumericCode.hpp"
#include "ReplyBuilder.hpp"

/* ------------------------------------------------------------------------- */
//	TopicCommand (RFC 2812 3.2.4)
/* ------------------------------------------------------------------------- */

/**
 * RFC 2812 3.2.4 — TOPIC
 *   Parameters: <channel> [ <topic> ]
 *   Numerics:
 *     - 451 ERR_NOTREGISTERED    (handled by CommandDispatcher)
 *     - 461 ERR_NEEDMOREPARAMS   (handled by CommandDispatcher)
 *     - 403 ERR_NOSUCHCHANNEL
 *     - 442 ERR_NOTONCHANNEL     (enforced for both topic query and modification)
 *     - 482 ERR_CHANOPRIVSNEEDED (when channel has +t and actor is not an operator)
 *     - 331 RPL_NOTOPIC          (query when no topic is set)
 *     - 332 RPL_TOPIC            (query when a topic is set)
 *     - Omitted (N/A in mandatory scope):
 *       477 ERR_NOCHANMODES, 333 RPL_TOPICWHOTIME (setter/setAt stored via IClock, not emitted)
 *
 * - Omitting <topic> queries the current topic (331/332).
 * - Passing an empty <topic> (e.g. `TOPIC #chan :`) clears the topic and broadcasts
 *   `:prefix TOPIC #chan :\r\n` to all channel members.
 */

// RFC 2812 3.2.4: clearing a topic must broadcast `TOPIC #chan :\r\n` with an explicit
// empty trailing delimiter (ReplyBuilder::buildEvent omits `:` when trailing is empty).
static std::string	formatTopicEvent(const CommandContext& ctx,
									 const Client& client,
									 const std::string& chanName,
									 const std::string& newTopic)
{
	if (newTopic.empty())
		return (":" + client.getPrefix() + " TOPIC " + chanName + " :\r\n");

	std::vector<std::string>	params(1, chanName);
	return (ctx.replyBuilder.buildEvent(client.getPrefix(), "TOPIC", params, newTopic));
}

bool	TopicCommand::requiresRegistration(void) const
{
	return (true);
}

std::size_t	TopicCommand::minParams(void) const
{
	return (1);
}

void	TopicCommand::execute(CommandContext& ctx, Client& client, const Message& msg)
{
	if (ctx.channels == NULL)
		return ;

	const std::string&	targetName = msg.getParam(0);
	Channel*			chan = ctx.channels->find(targetName);
	if (chan == NULL) {
		std::vector<std::string>	params(1, targetName);
		ctx.sendNumeric(client, ERR_NOSUCHCHANNEL, params, "No such channel");
		return ;
	}
	if (!chan->isMember(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_NOTONCHANNEL, params, "You're not on that channel");
		return ;
	}

	if (msg.paramCount() == 1) {
		std::vector<std::string>	params(1, chan->getName());
		if (chan->hasTopic())
			ctx.sendNumeric(client, RPL_TOPIC, params, chan->getTopic());
		else
			ctx.sendNumeric(client, RPL_NOTOPIC, params, "No topic is set");
		return ;
	}

	if (chan->isTopicRestricted() && !chan->isOperator(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_CHANOPRIVSNEEDED, params, "You're not channel operator");
		return ;
	}

	const std::string&	newTopic = msg.getParam(1);
	chan->setTopic(newTopic, client.getPrefix(), ctx.clock.now());
	ctx.broadcastChannel(*chan, formatTopicEvent(ctx, client, chan->getName(), newTopic));
}

/* ------------------------------------------------------------------------- */
//	InviteCommand (RFC 2812 3.2.7)
/* ------------------------------------------------------------------------- */

/**
 * RFC 2812 3.2.7 — INVITE
 *   Parameters: <nickname> <channel>
 *   Numerics:
 *     - 451 ERR_NOTREGISTERED    (handled by CommandDispatcher)
 *     - 461 ERR_NEEDMOREPARAMS   (handled by CommandDispatcher)
 *     - 401 ERR_NOSUCHNICK       (unknown or unregistered target nickname)
 *     - 403 ERR_NOSUCHCHANNEL    (intentional deviation from RFC 3.2.7 prose to match
 *                                 modern ircd practice and Channel::_invited ownership)
 *     - 442 ERR_NOTONCHANNEL     (actor is not on the target channel)
 *     - 443 ERR_USERONCHANNEL    (target is already a member of the channel)
 *     - 482 ERR_CHANOPRIVSNEEDED (when channel has +i and actor is not an operator)
 *     - 341 RPL_INVITING         (uses real-world/Irssi order `<nick> <channel>`)
 *     - Omitted (N/A in mandatory scope): 301 RPL_AWAY
 *
 * - Check order: 451 -> 461 -> 401 -> 403 -> 442 -> 443 -> 482.
 * - Any channel member may invite when +i is not set; only operators may invite under +i.
 * - On success, records invite on Channel, replies 341 to actor, and notifies target with INVITE.
 */
 
bool	InviteCommand::requiresRegistration(void) const
{
	return (true);
}

std::size_t	InviteCommand::minParams(void) const
{
	return (2);
}

void	InviteCommand::execute(CommandContext& ctx, Client& client, const Message& msg)
{
	if (ctx.channels == NULL)
		return ;

	const std::string&	targetNick = msg.getParam(0);
	const std::string&	chanName = msg.getParam(1);

	Client*	target = ctx.clients.findByNick(targetNick);
	if (target == NULL || !target->isRegistered()) {
		std::vector<std::string>	params(1, targetNick);
		ctx.sendNumeric(client, ERR_NOSUCHNICK, params, "No such nick/channel");
		return ;
	}

	Channel*	chan = ctx.channels->find(chanName);
	if (chan == NULL) {
		std::vector<std::string>	params(1, chanName);
		ctx.sendNumeric(client, ERR_NOSUCHCHANNEL, params, "No such channel");
		return ;
	}
	if (!chan->isMember(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_NOTONCHANNEL, params, "You're not on that channel");
		return ;
	}
	if (chan->isMember(target->getFd())) {
		std::vector<std::string>	params;
		params.reserve(2);
		params.push_back(target->getNickname());
		params.push_back(chan->getName());
		ctx.sendNumeric(client, ERR_USERONCHANNEL, params, "is already on channel");
		return ;
	}
	if (chan->isInviteOnly() && !chan->isOperator(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_CHANOPRIVSNEEDED, params, "You're not channel operator");
		return ;
	}

	chan->invite(target->getFd());

	// RFC 2812 5.1 erratum: modern ircds and Irssi expect `341 <actor> <targetNick> <channel>`.
	std::vector<std::string>	replyParams;
	replyParams.reserve(2);
	replyParams.push_back(target->getNickname());
	replyParams.push_back(chan->getName());
	ctx.sendNumeric(client, RPL_INVITING, replyParams, "");

	ctx.sender.send(
		target->getFd(),
		ctx.replyBuilder.buildEvent(client.getPrefix(), "INVITE", replyParams, ""));
}

/* ------------------------------------------------------------------------- */
//	KickCommand (RFC 2812 3.2.8)
/* ------------------------------------------------------------------------- */

/**
 * RFC 2812 3.2.8 — KICK
 *   Parameters: <channel> *( "," <channel> ) <user> *( "," <user> ) [<comment>]
 *   Numerics:
 *     - 451 ERR_NOTREGISTERED    (handled by CommandDispatcher)
 *     - 461 ERR_NEEDMOREPARAMS   (dispatcher for <2 params, or mismatched channel/user counts)
 *     - 403 ERR_NOSUCHCHANNEL
 *     - 442 ERR_NOTONCHANNEL
 *     - 482 ERR_CHANOPRIVSNEEDED
 *     - 441 ERR_USERNOTINCHANNEL (`<targetNick> <channel>`)
 *     - Omitted (N/A in mandatory scope): 476 ERR_BADCHANMASK
 *
 * - Supports either 1 channel with N users (`KICK #a bob,charlie`) or N channels paired 1:1
 *   with N users (`KICK #a,#b bob,charlie`); each kick emits an individual KICK line to all
 *   current channel members (including the kicked user) before removing the member.
 * - Omitted or empty <comment> defaults to the kicker's nickname.
 * - Re-looks up the channel on every iteration so self-kicks cannot cause UAF or stale op state.
 */

//* ------------------------------------------------------------------------- */
//	KICK helpers  
/* ------------------------------------------------------------------------- */

static void	kickSingleTarget(CommandContext& ctx,
							 const Client& client,
							 const std::string& chanName,
							 const std::string& targetNick,
							 const std::string& comment)
{
	Channel*	chan = ctx.channels->find(chanName);
	if (chan == NULL) {
		std::vector<std::string>	params(1, chanName);
		ctx.sendNumeric(client, ERR_NOSUCHCHANNEL, params, "No such channel");
		return ;
	}
	if (!chan->isMember(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_NOTONCHANNEL, params, "You're not on that channel");
		return ;
	}
	if (!chan->isOperator(client.getFd())) {
		std::vector<std::string>	params(1, chan->getName());
		ctx.sendNumeric(client, ERR_CHANOPRIVSNEEDED, params, "You're not channel operator");
		return ;
	}

	Client*	target = ctx.clients.findByNick(targetNick);
	if (target == NULL || !target->isRegistered() || !chan->isMember(target->getFd())) {
		std::vector<std::string>	params;
		params.reserve(2);
		params.push_back(targetNick);
		params.push_back(chan->getName());
		ctx.sendNumeric(client, ERR_USERNOTINCHANNEL, params, "They aren't on that channel");
		return ;
	}

	// Copy canonical name before removeIfEmpty() to avoid UAF on self-kick of last member.
	std::string					canonicalName = chan->getName();
	std::vector<std::string>	kickParams;
	kickParams.reserve(2);
	kickParams.push_back(canonicalName);
	kickParams.push_back(target->getNickname());

	ctx.broadcastChannel(
		*chan,
		ctx.replyBuilder.buildEvent(client.getPrefix(), "KICK", kickParams, comment));
	chan->removeMember(target->getFd());
	ctx.channels->removeIfEmpty(canonicalName);
}

static std::vector<std::string>	splitComma(const std::string& str)
{
	std::vector<std::string>	tokens;
	std::size_t					start = 0;

	while (true) {
		std::size_t	comma = str.find(',', start);
		if (comma == std::string::npos) {
			tokens.push_back(str.substr(start));
			break;
		}
		tokens.push_back(str.substr(start, comma - start));
		start = comma + 1;
	}
	return (tokens);
}

/* ------------------------------------------------------------------------- */
//	KICK main  
/* ------------------------------------------------------------------------- */

bool	KickCommand::requiresRegistration(void) const
{
	return (true);
}

std::size_t	KickCommand::minParams(void) const
{
	return (2);
}

void	KickCommand::execute(CommandContext& ctx, Client& client, const Message& msg)
{
	if (ctx.channels == NULL)
		return ;

	std::vector<std::string>	chans = splitComma(msg.getParam(0));
	std::vector<std::string>	users = splitComma(msg.getParam(1));
	if (chans.size() != 1 && chans.size() != users.size()) {
		std::vector<std::string>	params(1, "KICK");
		ctx.sendNumeric(client, ERR_NEEDMOREPARAMS, params, "Not enough parameters");
		return ;
	}

	std::string	comment = (msg.paramCount() >= 3 && !msg.getParam(2).empty())
						? msg.getParam(2) : client.getNickname();

	for (std::size_t i = 0; i < users.size(); ++i) {
		const std::string&	chanName = (chans.size() == 1) ? chans[0] : chans[i];
		kickSingleTarget(ctx, client, chanName, users[i], comment);
	}
}

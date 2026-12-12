NAME		= run_tests

CPPUTEST_HOME ?= $(HOME)/goinfre/cpputest

CXX			= c++
CXXFLAGS	= -Wall -Wextra -Woverloaded-virtual -Werror -std=c++98 -g -MMD -MP
CPPFLAGS	= -I../include -isystem $(CPPUTEST_HOME)/include

LDFLAGS		= -L$(CPPUTEST_HOME)/lib
LDLIBS		= -lCppUTestExt -lCppUTest

PROD_SRCDIR	= ../src
OBJDIR		= objs

TEST_SRCS	= AllTest.cpp \
			  SmokeTest.cpp \
			  TestDoublesTest.cpp \
			  IrcCaseMappingTest.cpp \
			  MessageTest.cpp \
			  MessageParserTest.cpp \
			  ClientTest.cpp \
			  ClientRegistryTest.cpp \
			  ChannelTest.cpp \
			  ChannelRegistryTest.cpp \
			  ReplyBuilderTest.cpp \
			  CommandDispatcherTest.cpp \
			  ConnectionCommandsTest.cpp \
			  JoinPartNamesTest.cpp \
			  MessagingCommandTest.cpp \
			  OperatorCommandTest.cpp \
			  ModeCommandTest.cpp \
			  IrcProtocolE2ETest.cpp

PROD_SRCS	= $(PROD_SRCDIR)/IrcCaseMapping.cpp \
			  $(PROD_SRCDIR)/Message.cpp \
			  $(PROD_SRCDIR)/MessageParser.cpp \
			  $(PROD_SRCDIR)/Client.cpp \
			  $(PROD_SRCDIR)/ClientRegistry.cpp \
			  $(PROD_SRCDIR)/Channel.cpp \
			  $(PROD_SRCDIR)/ChannelRegistry.cpp \
			  $(PROD_SRCDIR)/ReplyBuilder.cpp \
			  $(PROD_SRCDIR)/CommandContext.cpp \
			  $(PROD_SRCDIR)/CommandDispatcher.cpp \
			  $(PROD_SRCDIR)/ConnectionCommands.cpp \
			  $(PROD_SRCDIR)/ChannelCommands.cpp \
			  $(PROD_SRCDIR)/MessagingCommands.cpp \
			  $(PROD_SRCDIR)/OperatorCommands.cpp \
			  $(PROD_SRCDIR)/ModeHandlers.cpp \
			  $(PROD_SRCDIR)/ModeCommand.cpp \
			  $(PROD_SRCDIR)/IrcProtocol.cpp

TEST_OBJS	= $(TEST_SRCS:%.cpp=$(OBJDIR)/%.o)
PROD_OBJS	= $(PROD_SRCS:../src/%.cpp=$(OBJDIR)/src_%.o)
OBJS		= $(TEST_OBJS) $(PROD_OBJS)
DEPS		= $(OBJS:.o=.d)

all: $(NAME)

$(NAME): $(OBJS)
	$(CXX) $(OBJS) -o $(NAME) $(LDFLAGS) $(LDLIBS)

$(OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c $< -o $@

$(OBJDIR)/src_%.o: ../src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c $< -o $@

run: $(NAME)
	./$(NAME) -v

clean:
	rm -rf $(OBJDIR)

fclean: clean
	rm -f $(NAME)

re: fclean all

-include $(DEPS)

.PHONY: all run clean fclean re
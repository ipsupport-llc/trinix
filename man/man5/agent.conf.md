# AGENT.CONF(5)

## NAME

agent.conf - per-user coding agent settings

## SYNOPSIS

    ~/.config/agent/config

## DESCRIPTION

Each nonblank line contains a setting name followed by its value,
separated by whitespace. Lines whose first nonblank character is #
are comments. There is no quoting or inline comment syntax. The last
occurrence of a setting wins; unknown settings and missing values are
errors.

Settings are url (the OpenAI-compatible base URL), model (a model id),
context (a token count of at least 1000), key (the bearer token), effort
(none, minimal, low, medium, high or xhigh; omitted by default), api
(chat, the default, or responses), and theme (dark or light). Defaults are followed by file settings, then
OPENAI_BASE_URL, OPENAI_MODEL, AGENT_CONTEXT and OPENAI_API_KEY, then
agent's -u, -m, -c, -e and -a options. Empty environment values override file
values too.

A file containing a key is refused if any group or other permission
bit is set, even when the key is overridden by the environment. Use
chmod 600. Diagnostics do not show the key.

The full-screen /save command replaces this file with the current url,
model, api, context, theme and effort (when set) and retains an existing
file key. It never adds an environment key. The replacement has mode 600.
Effort goes in reasoning_effort for chat or reasoning.effort for responses;
when unset neither field is sent. Resuming a session restores its url,
model, api and effort without changing this configuration file.

## FILES

- ~/.config/agent/config

## EXAMPLES

    url http://127.0.0.1:8080/v1
    model local-model
    context 8192
    theme light

## STANDARDS

trinix's own format.

## SEE ALSO

agent(1), agent-log(5)

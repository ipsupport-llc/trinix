# AGENT.CONF(5)

## NAME

agent.conf - per-user coding agent settings

## SYNOPSIS

    ~/.config/agent/config.json

## DESCRIPTION

The file is one JSON object. It can hold `profile`, the name of the
selected profile, `theme` (`dark` or `light`), and `profiles`, an
object whose member names are profile names. A profile is an object
with any of:

- `url`: the OpenAI-compatible base URL;
- `model`: a model id;
- `api`: `chat` (the default) or `responses`;
- `effort`: `none`, `minimal`, `low`, `medium`, `high` or `xhigh`;
- `context`: a token count of at least 1000;
- `rounds`: rounds of tools for one task (default 100, 0 for no
  limit);
- `goal_rounds`: how often a task under a standing goal goes on by
  itself after an answer that does not say the goal is reached
  (default 10, 1 or more: a goal always stops);
- `thinking`: `show`, `fold` (the default) or `hide` for streamed
  reasoning;
- `temperature`: the sampling temperature sent with every request, a
  number from 0 to 2 (default 0.2). Lower is steadier for tool calls;
- `max_tokens`: the output cap of one answer in tokens (default 8192,
  0 sends no cap). Chat requests carry it as `max_tokens`, Responses
  requests as `max_output_tokens`. Raise it for models that write
  whole large files in one call;
- `sh_timeout`: seconds one sh call may run before its process group
  is killed (default 120, 0 for no limit). A call's own `timeout`
  argument overrides it for that call;
- `key`: the bearer token.

Every setting is optional. Defaults are followed by the selected
profile, then `OPENAI_BASE_URL`, `OPENAI_MODEL`, `AGENT_CONTEXT` and
`OPENAI_API_KEY`, then agent's `-u`, `-m`, `-c`, `-e` and `-a` options.
Empty environment values override file values too. When `profile` is
absent, the first profile in the object is selected.

A malformed file, an unknown setting, an invalid value or a selected
profile that does not exit is an error; the diagnostic says where a
JSON syntax error is. A file containing any profile key is refused if
any group or other permission bit is set, even when the key is
overridden by the environment. Use `chmod 600`. Diagnostics do not
show keys.

In full-screen mode, `/ai` lists the profiles with the current one
marked, and `/ai NAME` switches to one for the rest of the session.
`/save` writes the current url, model, api, context, rounds and
goal_rounds (when not their defaults), theme, thinking mode and effort
(when set) into the current profile and writes that profile's name as
`profile`. It retains a key already in that profile, keeps the other
profiles, and never adds a key from the environment. The replacement
has mode 600.

Sessions record the profile name. Resuming uses it when it still
exists, then restores the session's url, model, API and effort. The
configuration file itself is not changed.

For compatibility, when `config.json` does not exist agent reads the
old `~/.config/agent/config` key-value file as a profile named
`default`, and says once that `/save` writes `config.json`. The old
file is not deleted.

## FILES

- `~/.config/agent/config.json`
- `~/.config/agent/config` (the old format, read only when the JSON
  file is absent)

## EXAMPLES

    {
      "profile": "openai",
      "theme": "dark",
      "profiles": {
        "openai": {"url": "https://api.openai.com/v1", "model": "gpt-6-sol",
                   "api": "responses", "effort": "none", "context": 128000,
                   "thinking": "fold", "key": "sk-..."},
        "local":  {"url": "http://10.0.2.2:8080/v1", "model": "frognano",
                   "api": "chat", "context": 32768}
      }
    }

## STANDARDS

JSON (RFC 8259) in trinix's own layout.

## SEE ALSO

agent(1), agent-log(5), agent-session(5)

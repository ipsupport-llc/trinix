# AGENT-SESSION(5)

## NAME

agent-session - saved coding agent conversations

## SYNOPSIS

    ~/.local/share/agent/sessions/id.json

## DESCRIPTION

agent(1) saves a conversation as one JSON object, replacing the file
atomically after each message or tool result. The directory is created
with mode 700 and files with mode 600. The bearer key is not a field;
known key values are redacted from the stored text too. Source code,
tasks and command output remain private user data.

The object contains:

- id: an opaque session identifier, also the filename without .json.
  Its ordering prefix increases for each new session; its suffix is
  32 random hexadecimal digits.
- started: the start time in Unix seconds.
- cwd: the original working directory. Resume does not chdir.
- url, model, api, effort: the endpoint and model settings. An empty
  effort means unset. api is chat or responses.
- goal: the session's standing goal (agent(1), **/goal**), empty for
  none. Sessions saved before goals have no such field; resume
  reads it as none.
- messages: an ordered array of objects with kind, id and value strings.
  kind is system, user, assistant, tool, dropped, reasoning or thinking.
  id is the tool call id for tool results, otherwise empty. value is a
  JSON string encoding a chat-format message, a Responses reasoning item,
  or a thinking object. Assistant messages include their function calls.
  Reasoning items retain encrypted_content for the API round-trip;
  thinking objects hold plaintext reasoning only for display and replay,
  and are never sent back to the model.

The file contains the active model context, including dropped-output
markers when context trimming has occurred. /resume restores these
messages, not a summary. In full-screen mode they also rebuild the
transcript. An unmatched tool call on resume receives an interruption
result: the tool may already have run and is not rerun automatically.
Escape and Ctrl-C roll back the interrupted exchange, as in a live conversation.

Saving keeps the newest 100 session files by creation order and removes
older ones. /new and /clear leave the previous session available until
that limit removes it. Empty invocations that send no task need not
create a file. Concurrent agents should not resume the same session:
the last atomic replacement wins.

The session id's random suffix is also the session field in agent-log(5),
so a resumed conversation keeps its log identity. The log is optional;
it is not the resume file.

## FILES

- ~/.local/share/agent/sessions/*.json

## STANDARDS

trinix's own format.

## SEE ALSO

agent(1), agent.conf(5), agent-log(5)

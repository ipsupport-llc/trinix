# AGENT-LOG(5)

## NAME

agent-log - coding agent session records

## SYNOPSIS

    agent --log FILE [options] [task ...]

## DESCRIPTION

FILE is append-only JSON Lines: each line is a JSON object with these
fields:

- session: a random 32-digit hexadecimal id shared by one conversation,
  including resumed invocations. It is the suffix of its saved session
  id; /new starts a new one.
- timestamp: integer Unix time in seconds.
- event: request, answer, tool, speed or outcome.
- data: a string, described below.
- status: an integer, described below.

For request, data is the JSON request body (empty for GET /models),
without HTTP headers, and status is -1. For answer, data is the raw
endpoint body and status is the HTTP response status. A malformed body
is still recorded. Request bodies follow the selected chat or Responses
API; Responses uses input and instructions instead of messages.
Saved conversations for /resume are separate files, not these logs
(see agent-session(5)).

For tool, data is JSON containing id, name, arguments (the model's JSON
argument string), and result. Status is the shell exit status, negative
for a signal, or 0 for successful file tools and 1 for errors and
declined calls. Large tool results may be clipped as in agent(1).

For speed, data is JSON containing tokens, milliseconds,
tokens_per_second, and estimated. Tokens come from the stream's usage
when the endpoint sends it; otherwise they are estimated from streamed
text and estimated is true. Status is the same integer tokens-per-second
rate. One record follows each completed answer.

For outcome, data is finished (status 0), rounds_limit (3),
endpoint_failed (4), or cancelled (5). A full-screen invocation may
contain several task outcomes, including cancellation followed by a
successful task; process sessions using all their outcomes. Usage
errors before any task are not recorded.

The API key is redacted, but prompts, source files and command output
may be sensitive. Keep the log private. No command is executed to read
or replay a log.

## STANDARDS

trinix's own schema, encoded as JSON Lines. Timestamps have one-second
resolution; record order within a session is file order.

## SEE ALSO

agent(1), agent.conf(5)

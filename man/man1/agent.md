# AGENT(1)

## NAME

agent - a small coding agent that talks to an OpenAI-compatible endpoint

## SYNOPSIS

    pkg install agent
    agent [-y] [-P profile] [-m model] [-u url] [-c tokens] [-e effort]
          [-a api] [-r [id]] [--rounds n] [--log file] [task ...]

## DESCRIPTION

**agent** sends a task to an OpenAI-compatible `/chat/completions`
(default) or `/responses` endpoint and lets the model work in the
current directory through four tools:

- **sh** runs a command line with /bin/sh. Its standard input is
  empty; its output (standard output and error together, the first
  12000 characters' worth from each end) and its exit status go back
  to the model. A command may run for the profile's `sh_timeout`
  seconds (default 120, 0 for no limit; a call's own `timeout`
  argument, at most 3600, overrides it for that call); past that, the
  command's process group is killed (TERM, then KILL after a short
  grace) and the result ends with `[exit status 124]` and says it
  timed out, as timeout(1). At most 262144 characters of a command's
  output are kept, the first and last halves with the middle counted,
  read back in pieces, before the 12000-character cut for the model.
- **read** gives a text file with line numbers, a page at a time:
  *limit* lines (default 200) from line *offset* (default 1), lines
  longer than 500 characters cut, and where the rest begins.
- **write** writes a whole file, making its directory when missing.
- **edit** replaces a text that occurs exactly once in a file (every
  occurrence with `replace_all`). When the text is not found the
  result names the closest line, and says so when the text seems to
  carry a copied read line number.

The conventional names and argument keys models are trained on are
accepted as aliases: Read, Write, Edit and Bash for the tools;
`file_path` for `path`, `old_string` and `new_string` for `old` and
`new`, `cmd` for `command`, `text` for `content`. They run ours; the
names sent to the model stay ours. A task also stops early, with
status 3, when the same call with the same arguments fails three
times in a row with the same result, instead of spending all its
rounds on it.

It streams what the model says and each tool call with the first lines
of its result, and goes on until the model answers without calling a
tool (at most 100 rounds of tools for one task by default, see
**--rounds**; full-screen mode asks whether to go on). No statistics
follow a single answer: the current speed is in the status line, and
one quiet line ends a task, `[done: N rounds, T s, X tok at R tok/s;
context P% of C]`. A blank line parts the user's
message, each answer and each tool call from what went before. Every
line shown is wrapped by words to the terminal's width
(full-screen mode by the screen itself, the plain modes by agent; a
code point counts as one column, so Cyrillic wraps where it should,
and a word longer than the width is split rather than cut away). A
tool call shows as one header line cut to the width, a `*` marker,
the tool and the command or path (`▸ read TRYTON.md 261-520`,
`▸ sh make -j4`, `▸ edit agent.ty +3 -1`, `▸ write hello.c: 7
lines`); a multi-line command (a heredoc, a script) shows its first
line and `(+N lines)`, and **/cmd** shows its whole text. An edit
shows the removed lines in red and the added in green under its
header, each side folded past a few lines with the rest counted.
Other output is indented under the header, folded the same way, and
a failed call or a command with a nonzero status is in red with its
reason; the arguments as JSON are in the --log file and the
conversation, not on screen.
The model's markdown is shown as text: headings bold without their
`#`, bold and inline-code markers removed, a fenced block as an
indented `code` block in its own colour with no ``` lines, and list
items indented.

Every request offers the tools and sends a `temperature` and an output
cap from the profile (agent.conf(5): `temperature`, default 0.2, and
`max_tokens`, default 8192, 0 for no cap; the cap is `max_tokens` for
chat and `max_output_tokens` for Responses), so a server's own defaults
do not decide them. When a server or its chat template does not turn
the model's call into a native one, agent still runs a call the model
wrote as answer text: a `<tool_call>` block (the JSON form and the
Qwen/Hermes `<function=name><parameter=key>` form), a fenced json block,
or a bare `{name, arguments}` object, but only when it names one of
agent's tools and its arguments parse with the strings that tool needs;
agent says on screen that the call came as text. Arguments a server
sends as a JSON object instead of a string are taken as that object.
Once per task, an answer that announces an action ("Now I'll ...") but
calls no tool is not taken as the end: agent tells the model to call
the tool or finish, and goes on.

Its instructions tell the model how to use the tools (input is empty,
so nothing interactive works; read before edit, and copy *old* without
the line numbers) and what trinix has (POSIX sh, cc, make, ty, the
usual tools, pkg; Git is a package). They direct the model to read
/usr/share/doc/AGENTS.md, the system's programming guide, before writing code.

With *task* words, agent does that task and ends. Without them it reads
tasks a line at a time, keeping the conversation, until an empty line
or the end of its input. When the directory has an AGENTS.md, the
model gets it with its instructions.

Before each call of sh, write and edit agent shows it and asks `run
it? [y/n/a]`: y runs it, a runs it and every later one without asking,
anything else declines it (the model is told). read does not ask, and
neither does an sh that only looks: every command in it is on a short
read-only list (ls, cat, grep, find without -delete or -exec, head,
tail, wc, sort without -o, uniq, cut, tr, diff and the like) and it
contains no redirection or substitution. Anything else still asks;
the list decides only whether to ask, never what may run. There is no
separate search tool for that reason: exploration goes through these
commands without a prompt. With
-y it never asks: use that in a jail (`mkjail -n NAME`, `jexec NAME pkg
install agent`, then `jexec NAME agent -y ...`), where what the model
runs cannot reach the rest of the system.

### Full-screen mode

Without a task or -y, when both input and output are terminals, agent
opens an alternate screen. The conversation scrolls above the input;
tool results show three lines with the remaining line count. The status
line, in inverse video, holds its fields in a fixed order with none
empty: the profile, the model, the estimated context used as a
percent of -c (its size in short form, `1M`, `128K`), the standing
goal when one is set, cut to the room there is, and the state, with
the streaming tokens and speed while an answer arrives. While a request
waits or streams, or a tool runs, the state is a spinner with what is
happening and the seconds so far (`| thinking 12s`, then `receiving`,
or `tool sh`), ticking twice a second so silence never looks like a
hang, and the line ends in `Esc stops`. In the plain modes each
request first says `agent: waiting for MODEL (Ctrl-C stops) ...`. A
first line names the keys. Streamed text repaints at most
every 50 ms (and at each newline), and a view scrolled up with PgUp
keeps its place while an answer streams; PgDn returns to the newest
text. PgUp/PgDn scroll, Up/Down recall
input history kept across runs, and Left/Right, Home/End,
Backspace/Delete and Ctrl-U/K edit the input. A paste keeps its lines
(the terminal's bracketed paste: its newlines are text, not Enter), and
Alt-Enter adds a line by hand; the prompt then counts them ("3> ") and
shows each newline as a mark. Enter sends the whole text. y/n/a answers a tool
permission question with one key. Ctrl-T cycles the newest thinking
block through folded, hidden and whole. Resizing redraws the screen.

The input line stays live while the model or a tool works. Text typed
then can be edited as usual; Enter queues it and marks it as queued,
and it is sent when the current task ends. Escape or Ctrl-C cancels the
current task everywhere: while an answer is pending, while
the answer streams, at a tool permission question, and while an sh
command runs. A running command's process group gets TERM and, after a
short grace, KILL. The interrupted exchange is removed from the
conversation; completed tools are not undone. Typed input is left in
the line. Escape at an empty prompt does nothing. Ctrl-D or an empty
Enter exits. Terminal modes and the previous screen are restored on
exit and terminating signals. With a task, -y, or redirected input or
output, agent keeps its plain line interface and Ctrl-C cancellation.

A line that starts with / is a command for agent, not a task:

- **/help**: the keys and the commands.
- **/ai** [*name*]: list the configuration profiles, marking the
  current one with `*`; with a name, switch to that profile for the
  rest of the session. Keys are never shown.
- **/model** [*name*|*number*]: without a word, fetch `/models` and
  list the endpoint's model ids, numbered from 1, marking the current
  one with `*`. Select by name or by number in the last displayed list.
  A failed fetch reports the HTTP status and endpoint message and keeps
  the current model.
- **/url** [*url*], **/context** [*tokens*]: change what -u and -c set
  (without a word: show it).
- **/auto** [**on**|**off**]: run tools without asking, as -y, or ask
  again.
- **/theme** [**dark**|**light**]: colors for a terminal with a dark or a
  light background (without a word: switch). Dark is the default.
- **/think** [**show**|**fold**|**hide**]: show reasoning in full,
  fold it to its first lines once the answer starts, or hide it.
  Without a word, cycle the newest block. **/save** keeps the setting
  in the profile.
- **/effort** [*effort*]: show or set reasoning effort: none, minimal,
  low, medium, high or xhigh. When set it appears in the status line.
- **/api** [**chat**|**responses**]: show or select the API, as -a.
- **/sessions**: list saved sessions, newest first, numbered with their
  id, start time (Unix seconds), directory and first task line.
- **/resume** *number*|*id*: restore a session's messages, profile when it still exists,
  endpoint, model, API and effort, and redraw its transcript. Numbers refer to
  the last /sessions list. The working directory does not change. A
  session holds no key: the key after a resume is the restored
  profile's when it has one, else `$OPENAI_API_KEY`, else the key
  agent already had, so a resume never sends the next request
  without a key agent had before it.
- **/goal** [*text*|**off**]: without a word, show the session's
  standing goal; with text, set it; with **off**, clear it. While a
  goal is set it is in the status line and work goes on by itself
  (see below). A fresh session has no goal. In the plain modes,
  **/goal** and **/cmd** are commands too, so a goal can be set from
  a pipe or a script; the other commands are full-screen ones.
- **/cmd**: show the last sh command in full. Its header line shows
  only the first line, with `(+N lines)` for the rest.
- **/new**: start a fresh session and clear the screen, keeping the
  current settings. **/clear** is an alias; neither deletes the old
  session.
- **/demo**: show each kind of line and a question, sending nothing.
- **/quit**: leave, as Ctrl-D.

### Thinking and speed

Endpoints that stream reasoning as `reasoning_content` or `reasoning`
chat-completions deltas, and Responses API reasoning summaries, show it
in a labelled, indented thinking block apart from the answer. In
full-screen mode it folds to a few lines when the answer starts;
`/think` or Ctrl-T opens or hides it, and a profile's `thinking`
setting is `show`, `fold` (the default) or `hide`. Hidden reasoning
takes no screen room. For chat completions the answer's
`reasoning_content` is stored in its assistant message and sent back
with the conversation, as thinking models need for multi-turn tool
use (some endpoints reject the next request without it), and it
counts in the context. For Responses only the encrypted reasoning
items go back, never the summary text.

Answers stream as server-sent events. The status line shows the tokens
so far and tokens per second while text arrives: from the stream's
usage when present, else an estimate marked with `~`. In the plain
modes a streamed answer is printed a rendered, wrapped line at a time
as its lines complete. No line follows a single answer: the task's
one `[done: ...]` line holds its rounds, time, the answers' tokens
and their average rate, and --log records each answer's numbers.

### A standing goal

**/goal** *text* sets a standing goal for the session. It is saved
with the session, so a resume keeps it, and the status line shows
it, cut to fit. With each request the goal goes to the model at the
end of its system prompt (of `instructions`, for Responses), added
when the request is made, so setting or clearing it takes effect at
once. The model is told to say the goal is reached by ending its
answer with a line containing only `GOAL DONE`. That is a marker
line rather than a tool on purpose: it also works for models whose
tool calls arrive as text, and the user can see it in the answer.

While a goal is set, a task whose final answer does not carry that
line does not end: agent sends a short `Continue toward the
standing goal` message itself and goes on, saying `continuing
toward the goal (K of N)`. It stops when an answer ends with the
line (the goal is then reached and cleared), at Escape or Ctrl-C,
at an error, or after `goal_rounds` continuations (a profile
setting, agent.conf(5), 1 or more, default 10), whichever comes
first; at the limit it says the goal was not reached, leaves the
goal set, and ends with status 3 in the plain modes. A model that
never writes the line therefore still stops. Every task is under
the goal while it is set: clear it with **/goal off** for work
outside it. The rounds of tools of each round still count against
**--rounds** as usual.

Transient failures are retried at most three times with backoff (1, 2
and 4 seconds, or the response's `Retry-After` seconds, at most 60),
and each retry is said on screen with its wait: a connection that
cannot be made or closes before any answer, a TLS failure, HTTP 429
and HTTP 5xx. Nothing that already delivered answer bytes is retried,
so streamed text is never shown twice. Other failures are not retried.
A TLS failure that the certificate is not yet valid says to check the
clock (`date -u`, and ntpdate(8) to set it), because a guest whose
clock starts in the past rejects every real certificate that way.

An error event in the stream, a stream that ends before its final
chunk or `[DONE]`, a short non-streamed body, and an empty answer with
no tool call all fail the task with status 4 and say why; none of them
is reported as a finished answer. An answer that is only reasoning,
with no answer text and no tool call, is not a reply either: agent
says so on screen and asks the model once per task for the answer
itself, and a second such answer fails the task. A connection lost
while the answer is arriving (a reset, say from a server dying under a
long context) fails the task naming it: what is on screen is only part
of the answer, and none of it is run or kept as an answer. After such
a failure, a task in which no tool ran is taken back out of the
conversation, so the next task does not follow a dangling message and
can simply be sent again (Up recalls it as typed); when tools did
run, their results stay. Answer text sent as an array of
parts is read as its parts' text. When an answer stops at the output
limit (`finish_reason` length, or a Responses answer incomplete for
`max_output_tokens`), none of its tool calls run, because a call may
be cut in half; agent says so on screen, tells the model its call was
cut and to write less at once, and the task goes on.

### Skills

A skill is a directory holding a `SKILL.md`: instructions for one kind
of task, after optional front matter between `---` lines with `name:`
and `description:`. They are found in the project's `.agent/skills`,
then `~/.config/agent/skills`, then `/usr/share/agent/skills` (the
first of a name wins; without `name:` the directory's name is it). The
model sees each skill's name, description and path in its instructions
and reads a `SKILL.md` with the read tool when a task matches it.
**/NAME** [ARGS] runs one by hand, from the prompt, a pipe or the
command line: its instructions and the arguments become the task.
**/skills** lists them.

```
~/.config/agent/skills/release-notes/SKILL.md:
---
name: release-notes
description: write release notes from the git log since a tag
---
Run git log --oneline TAG..HEAD, group the commits by area, ...
```

In the full-screen mode Tab completes a /command or a skill's name as
far as the matches agree, and lists them when several are left; it
also completes the argument of /ai (the profiles), /theme, /think, /api,
/auto and /goal off.

### The context

agent knows the conversation's size in tokens from the usage each
answer reports (with no usage ever reported, a conservative token per
two and a half characters). Past three quarters of the context (-c)
it first stubs the `content` of older write calls in the history (the
model sees that the content was dropped, with its length; the file
itself is on disk) and caps any single message's content or reasoning
at 12000 characters, the newest included. Then it drops the output of
older tool calls, all but those of the last four messages, and then
whole older tasks, and says so; the model sees `[the output was
dropped to save context]` in their place. When the endpoint answers
that the context is exceeded, agent does the same but keeps only the
newest output and the newest write whole, and asks once more.

## OPTIONS

- **-P** *profile*, **--profile** *profile*: select a profile from
  ~/.config/agent/config.json before the other options apply. An
  unknown profile exits 2.
- **-a** *api*: chat (default) or responses. Responses sends instructions,
  message input and flat function tools; effort uses reasoning.effort.
  Reasoning output items, including encrypted content, are replayed
  with tool calls and outputs. Requests use store=false rather than
  previous_response_id so context dropping and saved sessions do not
  depend on server-side conversation storage.
- **-r** [*id* | *n*]: resume a saved session: by its id (its file's
  name under ~/.local/share/agent/sessions without .json), by its
  number in /sessions' list (newest first), or with neither the newest
  one started in this directory, else the newest of all (agent says
  where it was started). Restores its endpoint, model, API and effort
  in place of those options, and its profile when that still exists.
  The key is resolved as under **/resume**; it is never read from the
  session, which holds none. A 401 answer when no key is set anywhere
  says so and where to put one. To omit the id before a task, put another
  option after -r: `agent -r -y continue`. With no task it resumes in
  the normal full-screen or line mode. An unknown id, a number out of
  range, or no saved session at all exits 2.
- **-e** *effort*: reasoning effort (none, minimal, low, medium, high or
  xhigh). Unset by default: no reasoning_effort field is sent. Some
  models require none for tools on chat completions; the HTTP 400
  diagnostic suggests /effort none or /api responses.
- **-y**: run the calls without asking.
- **-m** *model*: the model's name (default `$OPENAI_MODEL`, else
  gpt-4.1-mini). `-m list` prints the numbered endpoint models in plain
  mode and exits without sending a task.
- **-u** *url*: the endpoint's base, to which `/chat/completions` or
  `/responses` is added (default `$OPENAI_BASE_URL`, else
  https://api.openai.com/v1).
  `http://` or `https://` (TLS 1.3, checked against
  /etc/ssl/certs/ca-certificates.crt).
- **-c** *tokens*: the model's context, 1000 or more (default
  `$AGENT_CONTEXT`, else 32768).

- **--rounds** *n*: stop a task after *n* rounds of tools (default
  100, or the profile's `rounds`; 0 for no limit). Full-screen mode
  asks whether to go on for *n* more instead of stopping.
- **--log** *file*: append JSON objects, one per line. Each has a random
  session id, a Unix timestamp in seconds, an event name, a data string
  and a numeric status. Request data is the JSON body without HTTP
  headers (empty for a models GET); answer data is the endpoint body
  (status is HTTP status).
  Tool data is JSON containing id, name, arguments and result, with its
  exit status (0 for successful file tools, 1 for errors or declined
  calls). Speed data is JSON containing tokens, milliseconds,
  tokens_per_second and whether the token count was estimated. Outcome
  data is finished, rounds_limit, endpoint_failed or
  cancelled, with the corresponding exit status. All tasks in one
  conversation share a session id (the random suffix of the saved
  session's id, also kept on resume). The API key is redacted from
  the log, the saved sessions and what is shown, in its plain and
  JSON-escaped forms; a key shorter than 8 characters is not, because
  it would also match inside ordinary words. Log files may
  still contain source code and command output; keep them private.

## EXIT STATUS

In plain modes: 0 when the model finishes without tool calls (or
reaches the standing goal); 2 for
usage, an invalid URL or invalid configuration; 3 when the round
limit is reached, the same failing call repeats three times in a
row, or a standing goal is not reached within `goal_rounds`
continuations; 4 for HTTP, JSON or network failure; 5 when cancelled
with Ctrl-C. Reading tasks from input stops on the first nonzero
outcome. Full-screen mode reports task failures and stays open.

## ENVIRONMENT

- **OPENAI_API_KEY**: sent as `Authorization: Bearer` when set. A
  local server (llama.cpp's, for one) usually needs none. jexec(8)
  without -l passes the environment on, so the key need not appear on
  a command line.
- **OPENAI_BASE_URL**, **OPENAI_MODEL**, **AGENT_CONTEXT**: the
  defaults of -u, -m and -c.
- **COLUMNS**: in the plain modes, the width lines are wrapped to
  when it is set to a number of 20 or more (else the terminal's
  width, or 80). Full-screen mode always uses the screen's width.

From inside the emulator the host is 10.0.2.2: a server on the host's
port 8080 is `-u http://10.0.2.2:8080/v1`.

## FILES

`~/.config/agent/config.json` holds a selected profile name, the
theme, and named profiles with url, model, api, effort, context,
thinking and key settings; see agent.conf(5). Precedence is built-in defaults,
the selected profile, environment, then -u/-m/-c/-e/-a. A file
containing any key must not have any group or other permissions; use
`chmod 600`. An unsafe key file is refused even if the environment
overrides it. Keys are never shown in diagnostics. When the JSON file
is absent, the old key-value `~/.config/agent/config` is read as the
profile `default` and left in place.

In full-screen mode, **/ai** lists or switches profiles. **/save**
writes the current url, model, api, context, theme, thinking mode and
effort (when set) into the current profile, mode 600. It preserves a key already in
that profile and the other profiles, but never copies a key from the
environment into it.

`~/.local/share/agent/history` holds the input history of full-screen
mode, one line per entry, mode 600. It is rewritten as each line is
submitted, keeps the newest 1000 entries, and is read when agent starts.
Lines beginning with a space are not kept.

`~/.local/share/agent/sessions/` holds a JSON file per conversation,
updated atomically as messages arrive and tools finish. Files have
mode 600; API keys are never stored. The newest 100 sessions are kept;
saving removes older ones. They contain source and tool output: keep
the directory private. Restored messages include tool calls and
results, not just the visible transcript; context dropping still
applies. After an interrupted save, unmatched calls get an interruption
result on resume, never an automatic rerun. See agent-session(5).

## NOTES

agent is a Tryton program (pkg/src/agent/agent.ty in the sources) and
runs under CPython too (`python3 tests/ty/pyrun.py
pkg/src/agent/agent.ty` loads the terminal module twin on the host). Tryton v1 has no floats and no JSON of mixed
types, so the answers are scanned by hand; a character beyond code
point 9841 (most emoji, CJK) is shown by its name, as `[U+1F642]`, on
screen, in the --log file and in what goes back to the model, instead
of a bare `?` that says nothing about which character it was. What a
tool runs or writes into a file keeps `?` for it, as before. A write
or edit whose arguments lost characters that way says so in its
result, with the count (`warning: N characters could not be
represented in trinix text and were written as '?'`), so the model
and the user can tell a file the model wrote from the file it meant
to write. Reasoning that endpoints send as
reasoning_content or reasoning chat deltas, or as Responses reasoning
summaries, is shown apart from the answer; chat reasoning_content is
sent back in the assistant messages, Responses summaries are not
(only their encrypted items are). In plain output, streamed reasoning cannot be folded away
retroactively; use thinking hide there when it is unwanted.

## EXAMPLES

    pkg install agent
    export OPENAI_API_KEY=...
    agent "write a C program that prints the primes below 100, build it and run it"

    mkjail -n code
    jexec code pkg install agent
    jexec code sh -c 'cd /root && agent -y -c 8192 -u http://10.0.2.2:8080/v1'

## SEE ALSO

ty(1), sh(1), timeout(1), agent.conf(5), agent-log(5), pkg(8), jail(8), mkjail(8)

# AGENT(1)

## NAME

agent - a small coding agent that talks to an OpenAI-compatible endpoint

## SYNOPSIS

    pkg install agent
    agent [-y] [-m model] [-u url] [-c tokens] [task ...]

## DESCRIPTION

**agent** sends a task to a chat model behind an OpenAI-compatible
`/chat/completions` endpoint and lets the model work in the current
directory through four tools:

- **sh** runs a command line with /bin/sh. Its standard input is
  empty; its output (standard output and error together, the first
  12000 characters' worth from each end) and its exit status go back
  to the model.
- **read** gives a text file with line numbers, a page at a time:
  *limit* lines (default 200) from line *offset* (default 1), lines
  longer than 500 characters cut, and where the rest begins.
- **write** writes a whole file, making its directory when missing.
- **edit** replaces a text that occurs exactly once in a file.

It prints what the model says and each tool call with the first lines
of its result, and goes on until the model answers without calling a
tool (at most 40 rounds of tools for one task); then it shows how much
of the context the conversation takes.

Its instructions tell the model how to use the tools (input is empty,
so nothing interactive works; read before edit, and copy *old* without
the line numbers) and what trinix has (POSIX sh, cc, make, ty, the
usual tools, pkg; no bash, python or git).

With *task* words, agent does that task and ends. Without them it reads
tasks a line at a time, keeping the conversation, until an empty line
or the end of its input. When the directory has an AGENTS.md, the
model gets it with its instructions.

Before each call of sh, write and edit agent shows it and asks `run
it? [y/n/a]`: y runs it, a runs it and every later one without asking,
anything else declines it (the model is told). read does not ask. With
-y it never asks: use that in a jail (`mkjail -n NAME`, `jexec NAME pkg
install agent`, then `jexec NAME agent -y ...`), where what the model
runs cannot reach the rest of the system.

### Full-screen mode

Without a task or -y, when both input and output are terminals, agent
opens an alternate screen. The conversation scrolls above the input;
tool results show three lines with the remaining line count. The status
line, in inverse video, gives the model, endpoint, estimated context
usage of -c, and state. A first line names the keys.
PgUp/PgDn scroll, Up/Down recall input history, and Left/Right,
Home/End, Backspace/Delete and Ctrl-U/K edit the input. y/n/a answers
a tool permission question with one key. Resizing redraws the screen.

Ctrl-C cancels a pending request and returns to input. The interrupted
exchange is removed from the conversation; completed tools are not
undone. Ctrl-D or an empty Enter exits. Terminal modes and the previous
screen are restored on exit and terminating signals. With a task, -y,
or redirected input or output, agent keeps its plain line interface.

A line that starts with / is a command for agent, not a task:

- **/help**: the keys and the commands.
- **/model** [*name*], **/url** [*url*], **/context** [*tokens*]: change
  what -m, -u and -c set (without a word: show it).
- **/auto** [**on**|**off**]: run tools without asking, as -y, or ask
  again.
- **/theme** [**dark**|**light**]: colors for a terminal with a dark or a
  light background (without a word: switch). Dark is the default.
- **/clear**: forget the conversation and clear the screen.
- **/demo**: show each kind of line and a question, sending nothing.
- **/quit**: leave, as Ctrl-D.

### The context

agent knows the conversation's size in tokens from the usage each
answer reports (without it, a token per three characters). Past three
quarters of the context (-c) it drops the output of older tool calls,
all but those of the last four messages, and then whole older tasks,
and says so; the model sees `[the output was dropped to save
context]` in their place. When the endpoint answers that the context
is exceeded, agent drops all output but the newest and older tasks,
and asks once more.

## OPTIONS

- **-y**: run the calls without asking.
- **-m** *model*: the model's name (default `$OPENAI_MODEL`, else
  gpt-4.1-mini).
- **-u** *url*: the endpoint's base, to which `/chat/completions` is
  added (default `$OPENAI_BASE_URL`, else https://api.openai.com/v1).
  `http://` or `https://` (TLS 1.3, checked against
  /etc/ssl/certs/ca-certificates.crt).
- **-c** *tokens*: the model's context, 1000 or more (default
  `$AGENT_CONTEXT`, else 32768).

## EXIT STATUS

0; 2 for a wrong command line or URL. A failed request ends the task
with a message, not agent.

## ENVIRONMENT

- **OPENAI_API_KEY**: sent as `Authorization: Bearer` when set. A
  local server (llama.cpp's, for one) usually needs none. jexec(8)
  without -l passes the environment on, so the key need not appear on
  a command line.
- **OPENAI_BASE_URL**, **OPENAI_MODEL**, **AGENT_CONTEXT**: the
  defaults of -u, -m and -c.

From inside the emulator the host is 10.0.2.2: a server on the host's
port 8080 is `-u http://10.0.2.2:8080/v1`.

## NOTES

agent is a Tryton program (pkg/src/agent/agent.ty in the sources) and
runs under CPython too (`python3 tests/ty/pyrun.py
pkg/src/agent/agent.ty` loads the terminal module twin on the host). Tryton v1 has no floats and no JSON of mixed
types, so the answers are scanned by hand; text beyond code point 9841
(most emoji) arrives as `?`. The answer is read whole, not streamed,
and a command that does not end holds agent with it.

## EXAMPLES

    pkg install agent
    export OPENAI_API_KEY=...
    agent "write a C program that prints the primes below 100, build it and run it"

    mkjail -n code
    jexec code pkg install agent
    jexec code sh -c 'cd /root && agent -y -c 8192 -u http://10.0.2.2:8080/v1'

## SEE ALSO

ty(1), sh(1), pkg(8), jail(8), mkjail(8)

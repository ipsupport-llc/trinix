# AGENT(1)

## NAME

agent - a small coding agent that talks to an OpenAI-compatible endpoint

## SYNOPSIS

    agent [-y] [-m model] [-u url] [task ...]

## DESCRIPTION

**agent** sends a task to a chat model behind an OpenAI-compatible
`/chat/completions` endpoint and lets the model work in the current
directory through three tools:

- **sh** runs a command line with /bin/sh. Its standard input is
  empty; its output (standard output and error together, the first
  12000 characters' worth from each end) and its exit status go back
  to the model.
- **write** writes a whole file, making its directory when missing.
- **edit** replaces a text that occurs exactly once in a file.

It prints what the model says and each tool call with the first lines
of its result, and goes on until the model answers without calling a
tool (at most 40 rounds of tools for one task).

With *task* words, agent does that task and ends. Without them it reads
tasks a line at a time, keeping the conversation, until an empty line
or the end of its input.

Before each call agent shows it and asks `run it? [y/n/a]`: y runs it,
a runs it and every later one without asking, anything else declines
it (the model is told). With -y it never asks: use that in a jail
(`mkjail -n NAME`, then `jexec NAME agent -y ...`), where what the
model runs cannot reach the rest of the system.

## OPTIONS

- **-y**: run the calls without asking.
- **-m** *model*: the model's name (default `$OPENAI_MODEL`, else
  gpt-4.1-mini).
- **-u** *url*: the endpoint's base, to which `/chat/completions` is
  added (default `$OPENAI_BASE_URL`, else https://api.openai.com/v1).
  `http://` or `https://` (TLS 1.3, checked against
  /etc/ssl/certs/ca-certificates.crt).

## EXIT STATUS

0; 2 for a wrong command line or URL. A failed request ends the task
with a message, not agent.

## ENVIRONMENT

- **OPENAI_API_KEY**: sent as `Authorization: Bearer` when set. A
  local server (llama.cpp's, for one) usually needs none. jexec(8)
  without -l passes the environment on, so the key need not appear on
  a command line.
- **OPENAI_BASE_URL**, **OPENAI_MODEL**: the defaults of -u and -m.

From inside the emulator the host is 10.0.2.2: a server on the host's
port 8080 is `-u http://10.0.2.2:8080/v1`.

## NOTES

agent is a Tryton program (os/bin/agent.ty in the sources) and runs
under CPython too. Tryton v1 has no floats and no JSON of mixed types,
so the answers are scanned by hand; text beyond code point 9841 (most
emoji) arrives as `?`. The answer is read whole, not streamed, and a
command that does not end holds agent with it.

## EXAMPLES

    export OPENAI_API_KEY=...
    agent "write a C program that prints the primes below 100, build it and run it"

    mkjail -n code
    jexec code sh -c 'cd /root && agent -y -u http://10.0.2.2:8080/v1'

## SEE ALSO

ty(1), sh(1), jail(8), mkjail(8)

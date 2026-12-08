# waitcmd

`waitcmd` reads standard input before launching a child program and connects the child’s stdin to that input. It stores data in memory and does not use a temporary file.

## Build

Linux, macOS, and Termux:

```sh
cc -std=c11 -O2 -Wall -Wextra waitcmd.c -o waitcmd
```

Windows with MSVC:

```bat
cl /std:c11 /O2 waitcmd.c
```

Packagers can omit the optional completion-output command by defining `WAITCMD_PACKAGED` when compiling:

```sh
cc -DWAITCMD_PACKAGED -std=c11 -O2 -Wall -Wextra waitcmd.c -o waitcmd
```

Windows builds do not include Bash completion support.

## Usage

```text
waitcmd [options] [--] executable [args...]
```

Options go before the executable. Use `--` if the executable name begins with `-`.

- `-m MiB`, `--memory MiB`, `--max-memory MiB`: set the input buffer limit. Default: `10` MiB.
- `-f`, `--fail`: if input exceeds the limit, report an error and do not start the child. This is the default.
- `-s`, `--stream`: if input exceeds the limit, start the child and stream input to it.

On Windows, slash-style options are also accepted: `/m:MiB`, `/memory:MiB`, `/max-memory:MiB`, `/fail`, and `/stream`. Slash-style options are not recognized on other platforms.

The size is specified in whole MiB. The limit applies to input retained in the buffer; it is not a cap on the program’s total memory use.

## Modes

In **fail mode**, `waitcmd` reads until EOF. If the input exceeds the configured limit, it exits with an error without starting the child. Otherwise, it starts the child after EOF and sends it the buffered bytes.

In **stream mode**, input that fits within the limit is also held until EOF. If input exceeds the limit, `waitcmd` starts the child, sends it the buffered bytes, and forwards the remaining input as it arrives. It may read one additional input chunk before detecting that the limit has been exceeded.

The child must read stdin for the pipe to make progress. Input is passed as bytes; on Windows, `waitcmd` switches its own stdin to binary mode.

## Examples

Run `jq` after EOF, allowing up to 20 MiB:

```sh
producer | ./waitcmd --memory 20 jq .
```

Reject input larger than 20 MiB without running `jq`:

```sh
producer | ./waitcmd -m 20 --fail jq .
```

Start `jq` if input exceeds 20 MiB, then stream the remaining input:

```sh
producer | ./waitcmd -m 20 --stream jq .
```

Windows example:

```bat
producer.exe | waitcmd.exe /m:20 /stream -- tool.exe arg1
```

## Bash completion

Non-packaged POSIX builds provide `--print-bash-completion`, which writes the completion script to standard output. For example:

```sh
mkdir -p completions
./waitcmd --print-bash-completion > completions/waitcmd
```

Install or source that file using a location supported by your Bash completion setup. The appropriate location varies by system. Packaged builds omit `--print-bash-completion`; the package manager should install the completion file. Windows builds do not include Bash completion support.

## Argument handling

The executable and its arguments are passed directly to the child; `waitcmd` does not invoke a shell. Shell quoting is needed when entering arguments in your own shell, but shell operators such as `|`, `>`, and `&&` are not interpreted by `waitcmd`.

To intentionally run a shell, pass the shell as the child:

```sh
producer | ./waitcmd sh -c 'some-command'
```

On Windows, `CreateProcessW` accepts a command-line string rather than an argument vector. `waitcmd` quotes arguments using Microsoft C runtime conventions. Programs using compatible argument parsing receive the arguments as intended; programs with custom Windows command-line parsing may interpret them differently.

## Exit status

On POSIX systems, `waitcmd` returns the child’s normal exit status, or `128 + signal number` if the child was terminated by a signal. On Windows, it propagates the child’s 32-bit exit code. Input-limit errors, launch failures, and I/O errors return a nonzero status.

## Authoring credit

Program written by GPT-6 Luna and Claude Haiku 5.5, via Duck.ai (DuckDuckGo), from the user’s requirements and review.

## License

This software is dedicated to the public domain under the Unlicense. To the extent that the dedication is not effective, the authors grant permission to use, copy, modify, publish, distribute, sublicense, and sell the software for any purpose, without restriction.

THE SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED.

## References

The moreutils `sponge(1)` manual describes a related tool: `sponge` reads standard input before writing it to a file. Unlike `sponge`, `waitcmd` passes the buffered input to a child program’s stdin.

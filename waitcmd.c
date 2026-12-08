#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <wchar.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#else
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(WAITCMD_ENABLE_BASH_COMPLETION) && defined(_WIN32)
#error "Bash completion support is not available on Windows"
#endif

#ifdef _WIN32
typedef wchar_t argchar;
#define A(s) L##s
#define argcmp wcscmp
#define argncmp wcsncmp
#define arglen wcslen
#define argstrtoull wcstoull
#else
typedef char argchar;
#define A(s) s
#define argcmp strcmp
#define argncmp strncmp
#define arglen strlen
#define argstrtoull strtoull
#endif

#if defined(WAITCMD_ENABLE_BASH_COMPLETION) && !defined(_WIN32)
#include "bash_completion.h"
#endif

#define MIB (1024u * 1024u)
#define CHUNK 8192u

typedef struct {
#ifdef _WIN32
    HANDLE process;
    HANDLE input;
#else
    pid_t process;
    int input;
#endif
} Child;

static int parse_size_mib(const argchar *text, size_t *bytes) {
    argchar *end;
    errno = 0;
    unsigned long long value = argstrtoull(text, &end, 10);

    if (errno || end == text || *end != A('\0') ||
        value > (unsigned long long)(SIZE_MAX / MIB)) {
        return -1;
    }

    *bytes = (size_t)value * MIB;
    return 0;
}

static int is_memory_option(const argchar *arg) {
    if (argcmp(arg, A("-m")) == 0 ||
        argcmp(arg, A("--memory")) == 0 ||
        argcmp(arg, A("--max-memory")) == 0) {
        return 1;
    }

#ifdef _WIN32
    return argcmp(arg, A("/m")) == 0 ||
           argcmp(arg, A("/memory")) == 0 ||
           argcmp(arg, A("/max-memory")) == 0;
#else
    return 0;
#endif
}

static const argchar *inline_memory_value(const argchar *arg) {
    const argchar *prefixes[] = {
        A("--memory="), A("--memory:"),
        A("--max-memory="), A("--max-memory:"),
        A("-m="),
        NULL
    };

    for (int i = 0; prefixes[i]; i++) {
        size_t n = arglen(prefixes[i]);
        if (argncmp(arg, prefixes[i], n) == 0)
            return arg + n;
    }

#ifdef _WIN32
    const argchar *win_prefixes[] = {
        A("/memory:"), A("/memory="),
        A("/max-memory:"), A("/max-memory="),
        A("/m:"), A("/m="),
        NULL
    };

    for (int i = 0; win_prefixes[i]; i++) {
        size_t n = arglen(win_prefixes[i]);
        if (argncmp(arg, win_prefixes[i], n) == 0)
            return arg + n;
    }
#endif

    return NULL;
}

static int is_fail_option(const argchar *arg) {
    if (argcmp(arg, A("-f")) == 0 ||
        argcmp(arg, A("--fail")) == 0) {
        return 1;
    }

#ifdef _WIN32
    return argcmp(arg, A("/f")) == 0 ||
           argcmp(arg, A("/fail")) == 0;
#else
    return 0;
#endif
}

static int is_stream_option(const argchar *arg) {
    if (argcmp(arg, A("-s")) == 0 ||
        argcmp(arg, A("--stream")) == 0) {
        return 1;
    }

#ifdef _WIN32
    return argcmp(arg, A("/s")) == 0 ||
           argcmp(arg, A("/stream")) == 0;
#else
    return 0;
#endif
}

static void usage(const argchar *program) {
#ifdef _WIN32
    fwprintf(stderr,
        L"Usage: %ls [-m|--memory MiB] [-f|--fail | -s|--stream] "
        L"[--] executable [args...]\n"
        L"Default: 10 MiB, fail mode.\n"
        L"Windows also accepts /m:MiB, /memory:MiB, /fail, and /stream.\n",
        program);
#else
    fprintf(stderr,
        "Usage: %s [-m|--memory MiB] [-f|--fail | -s|--stream] "
        "[--] executable [args...]\n"
        "Default: 10 MiB, fail mode.\n",
        program);
#endif
}

#ifdef _WIN32

static int append_wchars(wchar_t **buf, size_t *len, size_t *cap,
                         const wchar_t *src, size_t count) {
    if (count > SIZE_MAX - *len - 1)
        return -1;

    size_t needed = *len + count + 1;
    if (needed > *cap) {
        size_t new_cap = *cap ? *cap : 256;
        while (new_cap < needed) {
            if (new_cap > SIZE_MAX / 2) {
                new_cap = needed;
                break;
            }
            new_cap *= 2;
        }

        wchar_t *p = realloc(*buf, new_cap * sizeof **buf);
        if (!p)
            return -1;
        *buf = p;
        *cap = new_cap;
    }

    wmemcpy(*buf + *len, src, count);
    *len += count;
    (*buf)[*len] = L'\0';
    return 0;
}

static int append_repeated_wchar(wchar_t **buf, size_t *len, size_t *cap,
                                 wchar_t ch, size_t count) {
    for (size_t i = 0; i < count; i++) {
        if (append_wchars(buf, len, cap, &ch, 1) != 0)
            return -1;
    }
    return 0;
}

/* Quote one argument using Microsoft CRT command-line parsing rules. */
static int append_windows_arg(wchar_t **buf, size_t *len, size_t *cap,
                              const wchar_t *arg) {
    int quote = (*arg == L'\0') ||
                wcspbrk(arg, L" \t\n\v\"") != NULL;

    if (!quote)
        return append_wchars(buf, len, cap, arg, wcslen(arg));

    if (append_wchars(buf, len, cap, L"\"", 1) != 0)
        return -1;

    const wchar_t *p = arg;
    while (*p) {
        size_t slashes = 0;
        while (p[slashes] == L'\\')
            slashes++;

        p += slashes;

        if (*p == L'"') {
            if (append_repeated_wchar(buf, len, cap, L'\\',
                                      slashes * 2 + 1) != 0 ||
                append_wchars(buf, len, cap, L"\"", 1) != 0) {
                return -1;
            }
            p++;
        } else if (*p == L'\0') {
            if (append_repeated_wchar(buf, len, cap, L'\\',
                                      slashes * 2) != 0) {
                return -1;
            }
        } else {
            if (append_repeated_wchar(buf, len, cap, L'\\', slashes) != 0 ||
                append_wchars(buf, len, cap, p, 1) != 0) {
                return -1;
            }
            p++;
        }
    }

    return append_wchars(buf, len, cap, L"\"", 1);
}

static wchar_t *build_windows_command_line(wchar_t *const args[]) {
    wchar_t *line = NULL;
    size_t len = 0, cap = 0;

    for (size_t i = 0; args[i]; i++) {
        if (i && append_wchars(&line, &len, &cap, L" ", 1) != 0)
            goto fail;
        if (append_windows_arg(&line, &len, &cap, args[i]) != 0)
            goto fail;
    }

    /* CreateProcessW limit: at most 32,767 characters including NUL. */
    if (len > 32766)
        goto fail;

    return line;

fail:
    free(line);
    return NULL;
}

static HANDLE duplicate_std_handle(DWORD which) {
    HANDLE source = GetStdHandle(which);
    if (!source || source == INVALID_HANDLE_VALUE)
        return NULL;

    HANDLE copy = NULL;
    if (!DuplicateHandle(GetCurrentProcess(), source,
                         GetCurrentProcess(), &copy,
                         0, TRUE, DUPLICATE_SAME_ACCESS)) {
        return NULL;
    }
    return copy;
}

static int start_child(wchar_t *const args[], Child *child) {
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof sa);
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = NULL;
    HANDLE write_pipe = NULL;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        fprintf(stderr, "CreatePipe failed (%lu)\n", GetLastError());
        return -1;
    }

    /* Only the child should inherit the pipe's read end. */
    if (!SetHandleInformation(write_pipe, HANDLE_FLAG_INHERIT, 0)) {
        fprintf(stderr, "SetHandleInformation failed (%lu)\n", GetLastError());
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        return -1;
    }

    wchar_t *command_line = build_windows_command_line(args);
    if (!command_line) {
        fprintf(stderr, "Could not build command line (out of memory or too long).\n");
        CloseHandle(read_pipe);
        CloseHandle(write_pipe);
        return -1;
    }

    HANDLE stdout_copy = duplicate_std_handle(STD_OUTPUT_HANDLE);
    HANDLE stderr_copy = duplicate_std_handle(STD_ERROR_HANDLE);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    memset(&pi, 0, sizeof pi);

    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = read_pipe;
    si.hStdOutput = stdout_copy;
    si.hStdError = stderr_copy;

    BOOL ok = CreateProcessW(
        NULL, command_line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi
    );

    free(command_line);
    CloseHandle(read_pipe);
    if (stdout_copy)
        CloseHandle(stdout_copy);
    if (stderr_copy)
        CloseHandle(stderr_copy);

    if (!ok) {
        fprintf(stderr, "CreateProcessW failed (%lu)\n", GetLastError());
        CloseHandle(write_pipe);
        return -1;
    }

    CloseHandle(pi.hThread);
    child->process = pi.hProcess;
    child->input = write_pipe;
    return 0;
}

static int write_child(Child *child, const unsigned char *data, size_t len) {
    while (len > 0) {
        DWORD amount = len > 0xFFFFFFFFu ? 0xFFFFFFFFu : (DWORD)len;
        DWORD written = 0;

        if (!WriteFile(child->input, data, amount, &written, NULL) ||
            written == 0) {
            fprintf(stderr, "Writing to child failed (%lu)\n", GetLastError());
            return -1;
        }

        data += written;
        len -= written;
    }
    return 0;
}

static int finish_child(Child *child, unsigned long *exit_code) {
    CloseHandle(child->input);

    DWORD wait_result = WaitForSingleObject(child->process, INFINITE);
    if (wait_result != WAIT_OBJECT_0) {
        fprintf(stderr, "Waiting for child failed (%lu)\n", GetLastError());
        CloseHandle(child->process);
        return -1;
    }

    DWORD code;
    if (!GetExitCodeProcess(child->process, &code)) {
        fprintf(stderr, "GetExitCodeProcess failed (%lu)\n", GetLastError());
        CloseHandle(child->process);
        return -1;
    }

    CloseHandle(child->process);
    *exit_code = (unsigned long)code;
    return 0;
}

#else

static int start_child(char *const args[], Child *child) {
    int pipefd[2];
    if (pipe(pipefd) < 0) {
        perror("pipe");
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pipefd[1]);

        if (dup2(pipefd[0], STDIN_FILENO) < 0) {
            perror("dup2");
            _exit(126);
        }

        close(pipefd[0]);
        signal(SIGPIPE, SIG_DFL);
        execvp(args[0], args);
        perror("execvp");
        _exit(127);
    }

    close(pipefd[0]);
    child->process = pid;
    child->input = pipefd[1];
    return 0;
}

static int write_child(Child *child, const unsigned char *data, size_t len) {
    while (len > 0) {
        size_t amount = len > 1024u * 1024u ? 1024u * 1024u : len;
        ssize_t written = write(child->input, data, amount);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            perror("writing to child");
            return -1;
        }
        if (written == 0) {
            fprintf(stderr, "Writing to child returned zero bytes.\n");
            return -1;
        }

        data += (size_t)written;
        len -= (size_t)written;
    }
    return 0;
}

static int finish_child(Child *child, unsigned long *exit_code) {
    close(child->input);

    int status;
    while (waitpid(child->process, &status, 0) < 0) {
        if (errno == EINTR)
            continue;
        perror("waitpid");
        return -1;
    }

    if (WIFEXITED(status))
        *exit_code = (unsigned long)WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        *exit_code = (unsigned long)(128 + WTERMSIG(status));
    else
        *exit_code = 1;

    return 0;
}

#endif

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    size_t limit = 10u * MIB;
    int stream_mode = 0;
    int i = 1;

#ifdef _WIN32
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) {
        perror("_setmode(stdin)");
        return 1;
    }
#else
    signal(SIGPIPE, SIG_IGN);
#endif

    for (; i < argc; i++) {
        const argchar *arg = argv[i];

#if defined(WAITCMD_ENABLE_BASH_COMPLETION) && !defined(_WIN32)
        if (argcmp(arg, A("--print-bash-completion")) == 0) {
            size_t length = sizeof waitcmd_bash_completion - 1;
            if (fwrite(waitcmd_bash_completion, 1, length, stdout) != length ||
                fflush(stdout) == EOF) {
                perror("writing bash completion");
                return 1;
            }
            return 0;
        } else
#endif
        if (argcmp(arg, A("--")) == 0) {
            i++;
            break;
        } else if (is_memory_option(arg)) {
            if (++i >= argc || parse_size_mib(argv[i], &limit) != 0) {
                fprintf(stderr, "Invalid or missing memory limit (MiB).\n");
                usage(argv[0]);
                return 2;
            }
        } else if (inline_memory_value(arg)) {
            if (parse_size_mib(inline_memory_value(arg), &limit) != 0) {
                fprintf(stderr, "Invalid memory limit (MiB).\n");
                return 2;
            }
        } else if (is_fail_option(arg)) {
            stream_mode = 0;
        } else if (is_stream_option(arg)) {
            stream_mode = 1;
        } else if (arg[0] == A('-')) {
#ifdef _WIN32
            fwprintf(stderr, L"Unknown option: %ls\n", arg);
#else
            fprintf(stderr, "Unknown option: %s\n", arg);
#endif
            usage(argv[0]);
            return 2;
        } else {
            break;
        }
    }

    if (i >= argc) {
        usage(argv[0]);
        return 2;
    }

    argchar **child_args = &argv[i];

    unsigned char *buffer = malloc(limit ? limit : 1);
    if (!buffer) {
        perror("malloc");
        return 1;
    }

    size_t used = 0;
    int child_started = 0;
    Child child;
    unsigned char chunk[CHUNK];

    for (;;) {
        size_t n = fread(chunk, 1, sizeof chunk, stdin);

        if (n > 0) {
            if (!child_started && n > limit - used) {
                if (!stream_mode) {
                    fprintf(stderr,
                            "Input exceeds the configured limit; child not run.\n");
                    free(buffer);
                    return 1;
                }

                if (start_child(child_args, &child) != 0) {
                    free(buffer);
                    return 1;
                }
                child_started = 1;

                if (write_child(&child, buffer, used) != 0 ||
                    write_child(&child, chunk, n) != 0) {
                    unsigned long ignored;
                    finish_child(&child, &ignored);
                    free(buffer);
                    return 1;
                }
            } else if (child_started) {
                if (write_child(&child, chunk, n) != 0) {
                    unsigned long ignored;
                    finish_child(&child, &ignored);
                    free(buffer);
                    return 1;
                }
            } else {
                memcpy(buffer + used, chunk, n);
                used += n;
            }
        }

        if (n < sizeof chunk) {
            if (ferror(stdin)) {
                perror("reading stdin");
                if (child_started) {
                    unsigned long ignored;
                    finish_child(&child, &ignored);
                }
                free(buffer);
                return 1;
            }
            break;
        }
    }

    if (!child_started) {
        if (start_child(child_args, &child) != 0) {
            free(buffer);
            return 1;
        }
        child_started = 1;

        if (write_child(&child, buffer, used) != 0) {
            unsigned long ignored;
            finish_child(&child, &ignored);
            free(buffer);
            return 1;
        }
    }

    free(buffer);

    unsigned long child_exit_code;
    if (finish_child(&child, &child_exit_code) != 0)
        return 1;

#ifdef _WIN32
    ExitProcess((UINT)child_exit_code);
    return 1;
#else
    return (int)child_exit_code;
#endif
}

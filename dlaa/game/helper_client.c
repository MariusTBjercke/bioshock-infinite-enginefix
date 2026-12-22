#include "helper_client.h"
#include <stdio.h>
#include <string.h>

double now_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

// ---- the pipe -----------------------------------------------------------

// All bytes before the deadline, or 0. After a 0 the position in the stream is unknown, so the
// connection must not be used again.
static int transfer(helper* h, int write, void* data, DWORD size, double deadline)
{
    char* p = (char*)data;
    while (size) {
        OVERLAPPED o = { 0 };
        DWORD done = 0;
        double left;
        BOOL ok;
        o.hEvent = h->event;
        ResetEvent(h->event);
        ok = write ? WriteFile(h->pipe, p, size, NULL, &o) : ReadFile(h->pipe, p, size, NULL, &o);
        if (!ok && GetLastError() != ERROR_IO_PENDING) return 0;
        left = deadline - now_ms();
        if (WaitForSingleObject(h->event, left > 0 ? (DWORD)(left + 0.999) : 0) != WAIT_OBJECT_0) {
            CancelIoEx(h->pipe, &o);
            GetOverlappedResult(h->pipe, &o, &done, TRUE);   // Windows is done with "o" and "p" now
            SetLastError(WAIT_TIMEOUT);
            return 0;
        }
        if (!GetOverlappedResult(h->pipe, &o, &done, FALSE) || !done) return 0;
        p += done;
        size -= done;
    }
    return 1;
}

static const char* pipe_failed(void)
{
    return GetLastError() == WAIT_TIMEOUT ? "the helper did not answer in time" : "the connection to the helper is broken";
}

const char* helper_ask(helper* h, int type, const void* question, UINT question_size,
                       int answer_type, void* answer, UINT answer_size, double limit_ms)
{
    struct { DsfDlss5Header header; char payload[sizeof(DsfDlss5Configure)]; } m;
    DsfDlss5Header got;
    double deadline = now_ms() + limit_ms;
    if (question_size > sizeof m.payload) return "a question that is too long";
    memset(&m.header, 0, sizeof m.header);
    m.header.magic = DSF_DLSS5_MAGIC;
    m.header.type = (uint16_t)type;
    m.header.version = DSF_DLSS5_VERSION;
    m.header.size = question_size;
    if (question_size) memcpy(m.payload, question, question_size);
    if (!transfer(h, 1, &m, sizeof m.header + question_size, deadline)) return pipe_failed();
    if (!answer_type) return NULL;
    if (!transfer(h, 0, &got, sizeof got, deadline)) return pipe_failed();
    if (got.magic != DSF_DLSS5_MAGIC || got.version != DSF_DLSS5_VERSION) return "the helper speaks another protocol version";
    if (got.type != answer_type || got.size != answer_size) return "the helper gave an unexpected answer";
    if (!transfer(h, 0, answer, answer_size, deadline)) return pipe_failed();
    return NULL;
}

// ---- the process --------------------------------------------------------

static void helper_path(char* folder, char* exe)
{
    sprintf_s(folder, MAX_PATH, "%s\\" HELPER_FOLDER, g_dir);
    sprintf_s(exe, MAX_PATH, "%s\\" HELPER_EXE, folder);
}

int helper_installed(void)
{
    char folder[MAX_PATH], exe[MAX_PATH];
    if (strlen(g_dir) > MAX_PATH - 40) return 0;
    helper_path(folder, exe);
    return GetFileAttributesA(exe) != INVALID_FILE_ATTRIBUTES;
}

int helper_has_runtime(void)
{
    char path[MAX_PATH];
    if (strlen(g_dir) > MAX_PATH - 40) return 0;
    sprintf_s(path, MAX_PATH, "%s\\" HELPER_FOLDER "\\nvngx_dlss.dll", g_dir);
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

// Hidden, by its full path, and with a single handle of ours: one to the game itself, with which
// it takes the shared textures out and sees the game end.
static int create_process(helper* h, const char* options)
{
    char folder[MAX_PATH], exe[MAX_PATH], command[2 * MAX_PATH];
    char list[128];
    SIZE_T size = sizeof list;
    STARTUPINFOEXA si = { 0 };
    PROCESS_INFORMATION pi = { 0 };
    HANDLE self = NULL;
    DWORD error = 0;
    BOOL ok = FALSE;
    helper_path(folder, exe);
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &self,
                         PROCESS_DUP_HANDLE | SYNCHRONIZE, TRUE, 0)) return 0;
    sprintf_s(command, sizeof command, "\"%s\" --game-pid %lu --game-process %lu%s%s", exe, GetCurrentProcessId(),
              (DWORD)(uintptr_t)self, *options ? " " : "", options);
    si.StartupInfo.cb = sizeof si;
    si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)list;
    if (InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size)) {
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &self, sizeof self, NULL, NULL))
            ok = CreateProcessA(exe, command, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, NULL,
                                folder, &si.StartupInfo, &pi);
        error = GetLastError();
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }
    CloseHandle(self);
    if (!ok) { logf_("helper: cannot start %s (%lu)", exe, error); return 0; }
    CloseHandle(pi.hThread);
    h->process = pi.hProcess;
    h->pid = pi.dwProcessId;
    // A second way to end with the game: Windows ends it when our handle to the job is gone.
    h->job = CreateJobObjectA(NULL, NULL);
    if (h->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = { 0 };
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(h->job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
        AssignProcessToJobObject(h->job, h->process);
    }
    logf_("helper: started, process %lu", h->pid);
    return 1;
}

const char* helper_start(helper* h, const char* options)
{
    wchar_t name[64];
    double deadline;
    memset(h, 0, sizeof *h);
    h->pipe = INVALID_HANDLE_VALUE;
    h->event = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (!h->event || !create_process(h, options)) return "the helper cannot be started";
    swprintf_s(name, sizeof name / sizeof name[0], DSF_DLSS5_PIPE_FMT, GetCurrentProcessId());
    deadline = now_ms() + 10000;
    while (now_ms() < deadline) {
        ULONG server = 0;
        // Only identification: the other end cannot act with the game's rights.
        h->pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (h->pipe != INVALID_HANDLE_VALUE) {
            if (GetNamedPipeServerProcessId(h->pipe, &server) && server == h->pid) return NULL;
            return "the pipe belongs to another process";
        }
        if (WaitForSingleObject(h->process, 20) == WAIT_OBJECT_0) return "the helper ended right after its start";
    }
    return "the helper did not open its pipe";
}

void helper_stop(helper* h)
{
    if (h->pipe && h->pipe != INVALID_HANDLE_VALUE) {
        helper_ask(h, DSF_DLSS5_MSG_SHUTDOWN, NULL, 0, 0, NULL, 0, 100);
        CloseHandle(h->pipe);
    }
    if (h->process) {
        if (WaitForSingleObject(h->process, 2000) != WAIT_OBJECT_0) {
            TerminateProcess(h->process, 1);
            WaitForSingleObject(h->process, 2000);
            logf_("helper: did not end by itself and was stopped");
        }
        CloseHandle(h->process);
    }
    if (h->job) CloseHandle(h->job);
    if (h->event) CloseHandle(h->event);
    memset(h, 0, sizeof *h);
}

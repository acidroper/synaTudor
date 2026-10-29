#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "internal.h"

//Minimal USER32 emulation: window classes, message-only windows and thread
//message queues. Newer driver versions run a hidden window on a dedicated
//thread to receive power and session notifications, and stop that thread by
//posting WM_QUIT to it.

typedef LONG_PTR LRESULT;
typedef uintptr_t WPARAM;
typedef LONG_PTR LPARAM;
typedef uint16_t ATOM;
typedef struct win_window *HWND;

typedef LRESULT __winfnc WNDPROC(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_QUIT 0x0012
#define WM_NCCREATE 0x0081
#define WM_NCDESTROY 0x0082

#define GWLP_USERDATA (-21)

typedef struct {
    HWND hwnd;
    UINT message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD time;
    POINT pt;
    DWORD lPrivate;
} MSG;

typedef struct {
    UINT cbSize;
    UINT style;
    WNDPROC *lpfnWndProc;
    int cbClsExtra;
    int cbWndExtra;
    HANDLE hInstance;
    HANDLE hIcon;
    HANDLE hCursor;
    HANDLE hbrBackground;
    const char16_t *lpszMenuName;
    const char16_t *lpszClassName;
    HANDLE hIconSm;
} WNDCLASSEXW;

typedef struct {
    void *lpCreateParams;
    HANDLE hInstance;
    HANDLE hMenu;
    HWND hwndParent;
    int cy;
    int cx;
    int y;
    int x;
    LONG style;
    const char16_t *lpszName;
    const char16_t *lpszClass;
    DWORD dwExStyle;
} CREATESTRUCTW;

struct win_wndclass {
    struct win_wndclass *next;
    ATOM atom;
    char *name;
    WNDPROC *proc;
};

struct win_window {
    struct win_wndclass *cls;
    WNDPROC *proc;
    DWORD thread_id;
    LONG_PTR user_data;
};

struct win_msg_entry {
    struct win_msg_entry *next;
    DWORD thread_id;
    MSG msg;
};

__winfnc DWORD GetTickCount();

static pthread_mutex_t user_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t msg_cond = PTHREAD_COND_INITIALIZER;
static struct win_wndclass *wnd_classes;
static ATOM next_atom = 0xc000;
static struct win_msg_entry *msg_head, *msg_tail;

static bool is_atom(const char16_t *name) { return ((uintptr_t) name) < 0x10000; }

//Must be called with user_lock held
static struct win_wndclass *find_class(const char16_t *name) {
    char *cname = is_atom(name) ? NULL : winstr_to_str(name);
    struct win_wndclass *cls;
    for(cls = wnd_classes; cls; cls = cls->next) {
        if(cname ? strcmp(cls->name, cname) == 0 : cls->atom == (ATOM) (uintptr_t) name) break;
    }
    free(cname);
    return cls;
}

__winfnc ATOM RegisterClassExW(const WNDCLASSEXW *wc) {
    if(!wc || !wc->lpszClassName || is_atom(wc->lpszClassName)) {
        winerr_set_code(E_INVALIDARG);
        return 0;
    }

    struct win_wndclass *cls = (struct win_wndclass*) malloc(sizeof(struct win_wndclass));
    if(!cls) { winerr_set_errno(); return 0; }
    cls->name = winstr_to_str(wc->lpszClassName);
    cls->proc = wc->lpfnWndProc;

    cant_fail_ret(pthread_mutex_lock(&user_lock));
    cls->atom = next_atom++;
    cls->next = wnd_classes;
    wnd_classes = cls;
    cant_fail_ret(pthread_mutex_unlock(&user_lock));

    log_debug("Registered window class '%s' [atom 0x%x]", cls->name, cls->atom);
    return cls->atom;
}
WINAPI(RegisterClassExW)

__winfnc BOOL UnregisterClassW(const char16_t *name, HANDLE inst) {
    cant_fail_ret(pthread_mutex_lock(&user_lock));
    struct win_wndclass *cls = find_class(name);
    if(cls) {
        struct win_wndclass **pcls = &wnd_classes;
        while(*pcls != cls) pcls = &(*pcls)->next;
        *pcls = cls->next;
    }
    cant_fail_ret(pthread_mutex_unlock(&user_lock));

    if(!cls) {
        winerr_set();
        return FALSE;
    }

    free(cls->name);
    free(cls);
    return TRUE;
}
WINAPI(UnregisterClassW)

__winfnc HWND CreateWindowExW(DWORD ex_style, const char16_t *class_name, const char16_t *window_name, DWORD style, int x, int y, int width, int height, HWND parent, HANDLE menu, HANDLE instance, void *param) {
    cant_fail_ret(pthread_mutex_lock(&user_lock));
    struct win_wndclass *cls = find_class(class_name);
    cant_fail_ret(pthread_mutex_unlock(&user_lock));

    if(!cls) {
        log_warn("CreateWindowExW called with unknown window class");
        winerr_set();
        return NULL;
    }

    //Allocate window
    struct win_window *wnd = (struct win_window*) malloc(sizeof(struct win_window));
    if(!wnd) { winerr_set_errno(); return NULL; }
    wnd->cls = cls;
    wnd->proc = cls->proc;
    wnd->thread_id = win_get_thread_id();
    wnd->user_data = 0;

    //Send creation messages
    CREATESTRUCTW cs = {
        .lpCreateParams = param,
        .hInstance = instance,
        .hMenu = menu,
        .hwndParent = parent,
        .cy = height, .cx = width,
        .y = y, .x = x,
        .style = (LONG) style,
        .lpszName = window_name,
        .lpszClass = class_name,
        .dwExStyle = ex_style
    };

    if(!wnd->proc(wnd, WM_NCCREATE, 0, (LPARAM) &cs) || wnd->proc(wnd, WM_CREATE, 0, (LPARAM) &cs) == -1) {
        log_warn("Window procedure of class '%s' rejected window creation", cls->name);
        free(wnd);
        winerr_set();
        return NULL;
    }

    log_debug("Created window %p of class '%s' on thread %u", wnd, cls->name, wnd->thread_id);
    return wnd;
}
WINAPI(CreateWindowExW)

__winfnc BOOL DestroyWindow(HWND hwnd) {
    if(!hwnd) {
        winerr_set();
        return FALSE;
    }

    hwnd->proc(hwnd, WM_DESTROY, 0, 0);
    hwnd->proc(hwnd, WM_NCDESTROY, 0, 0);

    //Drop messages still queued for the window
    cant_fail_ret(pthread_mutex_lock(&user_lock));
    struct win_msg_entry **pent = &msg_head;
    msg_tail = NULL;
    while(*pent) {
        struct win_msg_entry *ent = *pent;
        if(ent->msg.hwnd == hwnd) {
            *pent = ent->next;
            free(ent);
        } else {
            msg_tail = ent;
            pent = &ent->next;
        }
    }
    cant_fail_ret(pthread_mutex_unlock(&user_lock));

    log_debug("Destroyed window %p", hwnd);
    free(hwnd);
    return TRUE;
}
WINAPI(DestroyWindow)

__winfnc LRESULT DefWindowProcW(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    return (msg == WM_NCCREATE) ? TRUE : 0;
}
WINAPI(DefWindowProcW)

__winfnc LRESULT CallWindowProcW(WNDPROC *proc, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    return proc(hwnd, msg, wparam, lparam);
}
WINAPI(CallWindowProcW)

__winfnc LONG_PTR GetWindowLongPtrW(HWND hwnd, int idx) {
    if(idx != GWLP_USERDATA) {
        log_warn("GetWindowLongPtrW called with unsupported index %d", idx);
        winerr_set();
        return 0;
    }
    return hwnd->user_data;
}
WINAPI(GetWindowLongPtrW)

__winfnc LONG_PTR SetWindowLongPtrW(HWND hwnd, int idx, LONG_PTR val) {
    if(idx != GWLP_USERDATA) {
        log_warn("SetWindowLongPtrW called with unsupported index %d", idx);
        winerr_set();
        return 0;
    }
    LONG_PTR old_val = hwnd->user_data;
    hwnd->user_data = val;
    return old_val;
}
WINAPI(SetWindowLongPtrW)

static void post_msg(DWORD thread_id, HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    struct win_msg_entry *ent = (struct win_msg_entry*) malloc(sizeof(struct win_msg_entry));
    if(!ent) { perror("Couldn't allocate window message"); abort(); }
    ent->next = NULL;
    ent->thread_id = thread_id;
    ent->msg = (MSG) { .hwnd = hwnd, .message = msg, .wParam = wparam, .lParam = lparam, .time = GetTickCount() };

    cant_fail_ret(pthread_mutex_lock(&user_lock));
    if(msg_tail) msg_tail->next = ent;
    else msg_head = ent;
    msg_tail = ent;
    cant_fail_ret(pthread_cond_broadcast(&msg_cond));
    cant_fail_ret(pthread_mutex_unlock(&user_lock));
}

__winfnc BOOL PostThreadMessageW(DWORD thread_id, UINT msg, WPARAM wparam, LPARAM lparam) {
    log_debug("Posting message 0x%x to thread %u", msg, thread_id);
    post_msg(thread_id, NULL, msg, wparam, lparam);
    return TRUE;
}
WINAPI(PostThreadMessageW)

__winfnc BOOL GetMessageW(MSG *msg, HWND hwnd, UINT filter_min, UINT filter_max) {
    if(hwnd || filter_min || filter_max) log_warn("GetMessageW message filters aren't supported");
    DWORD thread_id = win_get_thread_id();

    //Wait for a message for the current thread
    cant_fail_ret(pthread_mutex_lock(&user_lock));
    struct win_msg_entry *ent, *prev;
    for(;;) {
        for(prev = NULL, ent = msg_head; ent; prev = ent, ent = ent->next) {
            if(ent->thread_id == thread_id) break;
        }
        if(ent) break;
        cant_fail_ret(pthread_cond_wait(&msg_cond, &user_lock));
    }

    //Dequeue it
    if(prev) prev->next = ent->next;
    else msg_head = ent->next;
    if(msg_tail == ent) msg_tail = prev;
    cant_fail_ret(pthread_mutex_unlock(&user_lock));

    *msg = ent->msg;
    free(ent);
    return msg->message != WM_QUIT;
}
WINAPI(GetMessageW)

__winfnc BOOL TranslateMessage(const MSG *msg) {
    return FALSE;
}
WINAPI(TranslateMessage)

__winfnc LRESULT DispatchMessageW(const MSG *msg) {
    if(!msg->hwnd) return 0;
    return msg->hwnd->proc(msg->hwnd, msg->message, msg->wParam, msg->lParam);
}
WINAPI(DispatchMessageW)

__winfnc HANDLE BeginPaint(HWND hwnd, void *paint) {
    return NULL;
}
WINAPI(BeginPaint)

__winfnc BOOL EndPaint(HWND hwnd, const void *paint) {
    return TRUE;
}
WINAPI(EndPaint)

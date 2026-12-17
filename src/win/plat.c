// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Windows: ventanas Win32 + EGL/GLES2 de ANGLE (que traduce a Direct3D 11), bucle de mensajes,
 * timers, Shift global por un hook de teclado de bajo nivel, bandeja (Shell_NotifyIcon),
 * selector de archivos, procesos hijos y portapapeles.
 *
 * Coordenadas: el proceso es "per-monitor DPI aware v2", así que Windows habla en píxeles físicos.
 * El resto del programa piensa en píxeles lógicos por monitor (como Wayland). Para que cierre, el
 * origen de cada monitor queda en físico y lo de adentro se divide por su escala: un punto lógico
 * es  origen_físico + (físico - origen_físico) / escala. Así ningún par de monitores se pisa.
 *
 * El popup va con DirectComposition (fondo con transparencia y esquinas redondeadas de verdad) si
 * ANGLE lo soporta; si no (Wine), opaco y con una región redondeada.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <winhttp.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "actualizar.h" /* YOMI_VERSION */
#include "plat.h"
#include "popup_ui.h"
#include "texto.h"

#define WM_TRAY (WM_APP + 1)
#define WM_PRIMER_DIBUJO (WM_APP + 2)

static const PlatEntrada *ent;
static HINSTANCE inst;
static HWND oculta; /* recibe lo de la bandeja y el portapapeles */
static HANDLE despertar; /* evento: hay algo para plat_esperar (Ctrl+C, proceso, selector) */
static volatile LONG pidio_salir;

static EGLDisplay edpy;
static EGLConfig ecfg;
static EGLContext ectx;
static int dcomp;            /* ANGLE sabe presentar por DirectComposition (alfa real) */
static int excluir_captura;  /* SetWindowDisplayAffinity anduvo: el popup no sale en la captura */

/* ---------- consola, Ctrl+C, reloj ---------- */

static BOOL WINAPI ctrl_c(DWORD t)
{
    (void)t;
    InterlockedExchange(&pidio_salir, 1);
    if (despertar) SetEvent(despertar);
    return TRUE;
}

/* El ejecutable es de ventanas (no abre una consola propia); si lo lanzan desde una, escribe ahí. */
__attribute__((constructor)) static void consola(void)
{
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCtrlHandler(ctrl_c, TRUE);
    }
}

double plat_ms(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* ---------- utilidades de texto ---------- */

static wchar_t *a_ancho(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc(sizeof *w * (size_t)(n > 0 ? n : 1));
    if (w && !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0;
    return w;
}

static char *a_utf8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = malloc((size_t)(n > 0 ? n : 1));
    if (s && !WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL)) s[0] = 0;
    return s;
}

/* ---------- monitores ---------- */

static double escala_de(HMONITOR hm)
{
    UINT dx = 96, dy = 96;
    if (FAILED(GetDpiForMonitor(hm, MDT_EFFECTIVE_DPI, &dx, &dy)) || !dx) dx = 96;
    return dx / 96.0;
}

static void llenar_monitor(HMONITOR hm, Monitor *m)
{
    MONITORINFOEXA mi = {.cbSize = sizeof mi};
    GetMonitorInfoA(hm, (MONITORINFO *)&mi);
    memset(m, 0, sizeof *m);
    snprintf(m->nombre, sizeof m->nombre, "%s", mi.szDevice);
    m->x = mi.rcMonitor.left;
    m->y = mi.rcMonitor.top;
    m->w = mi.rcMonitor.right - mi.rcMonitor.left;
    m->h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    m->escala = escala_de(hm);
    DEVMODEA dm = {.dmSize = sizeof dm};
    if (EnumDisplaySettingsA(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && (dm.dmFields & DM_DISPLAYORIENTATION))
        m->transform = (int)dm.dmDisplayOrientation;
}

int plat_cursor(int *x, int *y)
{
    POINT p;
    if (!GetCursorPos(&p)) return -1;
    Monitor m;
    llenar_monitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &m);
    *x = m.x + (int)floor((p.x - m.x) / m.escala);
    *y = m.y + (int)floor((p.y - m.y) / m.escala);
    return 0;
}

typedef struct {
    int x, y, hallado;
    Monitor *m;
} BuscaMon;

static BOOL CALLBACK un_monitor(HMONITOR hm, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc; (void)r;
    BuscaMon *b = (BuscaMon *)lp;
    Monitor m;
    llenar_monitor(hm, &m);
    if (b->x >= m.x && b->y >= m.y && b->x < m.x + (int)(m.w / m.escala) && b->y < m.y + (int)(m.h / m.escala)) {
        *b->m = m;
        b->hallado = 1;
        return FALSE;
    }
    return TRUE;
}

int plat_monitor_en(int x, int y, Monitor *m)
{
    BuscaMon b = {x, y, 0, m};
    EnumDisplayMonitors(NULL, NULL, un_monitor, (LPARAM)&b);
    if (b.hallado) return 0;
    POINT p = {x, y};
    llenar_monitor(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), m);
    return 0;
}

/* ---------- superficies ---------- */

struct SupPlat {
    HWND hwnd;
    EGLSurface es;
    int popup;
    int dentro; /* el mouse está encima (para mandar enter/leave) */
    int con_dcomp;
};

static int forma_cursor;

int plat_transparencia(void) { return dcomp; }
int plat_blur_compositor(void) { return 0; } /* el blur del popup lo hace el programa, desde la captura */

static void cursor_aplicar(void)
{
    static HCURSOR c[3];
    if (!c[0]) {
        c[0] = LoadCursor(NULL, IDC_ARROW);
        c[1] = LoadCursor(NULL, IDC_HAND);
        c[2] = LoadCursor(NULL, IDC_IBEAM);
    }
    SetCursor(c[forma_cursor >= 0 && forma_cursor < 3 ? forma_cursor : 0]);
}

void plat_cursor_forma(int forma)
{
    forma_cursor = forma;
    POINT p;
    GetCursorPos(&p);
    HWND w = WindowFromPoint(p);
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) cursor_aplicar();
}

int plat_ctrl(void) { return (GetKeyState(VK_CONTROL) & 0x8000) != 0; }

static void superficie_egl(Sup *s)
{
    if (s->p->es) {
        eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ectx);
        eglDestroySurface(edpy, s->p->es);
        s->p->es = EGL_NO_SURFACE;
    }
    const EGLint con_dc[] = {EGL_DIRECT_COMPOSITION_ANGLE, EGL_TRUE, EGL_NONE};
    s->p->es = eglCreateWindowSurface(edpy, ecfg, (EGLNativeWindowType)s->p->hwnd, s->p->con_dcomp ? con_dc : NULL);
    if (s->p->es == EGL_NO_SURFACE) {
        fprintf(stderr, "EGL: no pude crear la superficie (0x%x)\n", eglGetError());
        return;
    }
    eglMakeCurrent(edpy, s->p->es, s->p->es, ectx);
    eglSwapInterval(edpy, 0); /* no esperar al vblank */
}

/* Tamaño del buffer = lógico × escala. */
static void calcular_buffer(Sup *s)
{
    s->bw = (int)(s->w * s->escala + 0.5);
    s->bh = (int)(s->h * s->escala + 0.5);
    if (s->bw < 1) s->bw = 1;
    if (s->bh < 1) s->bh = 1;
}

/* Sin DirectComposition no hay alfa: se recortan las esquinas con una región. */
static void region_redondeada(Sup *s)
{
    if (!s->p->popup || s->p->con_dcomp) return;
    int r = (int)(POP_RADIO_BORDE * s->escala + 0.5);
    SetWindowRgn(s->p->hwnd, CreateRoundRectRgn(0, 0, s->bw + 1, s->bh + 1, 2 * r, 2 * r), TRUE);
}

void sup_pintar(Sup *s)
{
    if (!s->p || !s->configurado || !s->p->es) return;
    eglMakeCurrent(edpy, s->p->es, s->p->es, ectx);
    dibujo_inicio(s->bw, s->bh);
    s->pintar(s);
    dibujo_fin();
    eglSwapBuffers(edpy, s->p->es);
}

static void refrescar(Sup *s)
{
    if (s->refrescar) s->refrescar(s);
    else sup_pintar(s);
}

static void sup_reset_interno(Sup *s)
{
    void (*pintar)(Sup *) = s->pintar, (*refr)(Sup *) = s->refrescar;
    int blur = s->blur, recibe = s->recibe;
    memset(s, 0, sizeof *s);
    s->pintar = pintar;
    s->refrescar = refr;
    s->blur = blur;
    s->recibe = recibe;
}

void sup_input(Sup *s, int recibe)
{
    s->recibe = recibe;
    if (!s->p || !s->p->popup) return;
    /* WS_EX_TRANSPARENT (con LAYERED) hace que los clics pasen a la ventana de abajo, aunque sea
     * de otro proceso (un juego). */
    LONG_PTR ex = GetWindowLongPtrW(s->p->hwnd, GWL_EXSTYLE);
    ex = recibe ? ex & ~(LONG_PTR)WS_EX_TRANSPARENT : ex | WS_EX_TRANSPARENT;
    SetWindowLongPtrW(s->p->hwnd, GWL_EXSTYLE, ex);
}

static HWND crear_hwnd(Sup *s, DWORD ex, DWORD estilo, const wchar_t *titulo, int x, int y, int w, int h)
{
    return CreateWindowExW(ex, L"yomiocr", titulo, estilo, x, y, w, h, NULL, NULL, inst, s);
}

void sup_popup(Sup *s, const Monitor *m, int x, int y, int w, int h)
{
    int px = m->x + (int)lround(x * m->escala), py = m->y + (int)lround(y * m->escala);
    if (!s->p) {
        sup_reset_interno(s);
        s->p = calloc(1, sizeof *s->p);
        s->p->popup = 1;
        s->p->con_dcomp = dcomp;
        s->escala = m->escala;
        s->w = w;
        s->h = h;
        calcular_buffer(s);
        DWORD ex = WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED;
        if (dcomp) ex |= WS_EX_NOREDIRECTIONBITMAP;
        s->p->hwnd = crear_hwnd(s, ex, WS_POPUP, L"yomiocr", px, py, s->bw, s->bh);
        if (!s->p->hwnd) {
            fprintf(stderr, "no pude crear el popup (%lu)\n", GetLastError());
            free(s->p);
            s->p = NULL;
            return;
        }
        SetLayeredWindowAttributes(s->p->hwnd, 0, 255, LWA_ALPHA);
        /* que no salga en las capturas: así no hace falta esperar a que desaparezca */
        excluir_captura = SetWindowDisplayAffinity(s->p->hwnd, 0x11 /* WDA_EXCLUDEFROMCAPTURE */) != 0;
        sup_input(s, s->recibe);
        region_redondeada(s);
        superficie_egl(s);
        s->configurado = 1;
        sup_pintar(s); /* primero el dibujo, después se muestra: sin un cuadro vacío */
        ShowWindow(s->p->hwnd, SW_SHOWNOACTIVATE);
        return;
    }
    if (w != s->w || h != s->h || m->escala != s->escala) {
        s->w = w;
        s->h = h;
        s->escala = m->escala;
        calcular_buffer(s);
        SetWindowPos(s->p->hwnd, HWND_TOPMOST, px, py, s->bw, s->bh, SWP_NOACTIVATE);
        region_redondeada(s);
        superficie_egl(s); /* la cadena de buffers nueva ya nace del tamaño justo */
        refrescar(s);
    } else {
        SetWindowPos(s->p->hwnd, HWND_TOPMOST, px, py, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE);
        sup_pintar(s);
    }
}

void sup_ventana(Sup *s, const char *titulo, int w, int h)
{
    sup_reset_interno(s);
    s->p = calloc(1, sizeof *s->p);
    POINT c;
    GetCursorPos(&c);
    HMONITOR hm = MonitorFromPoint(c, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {.cbSize = sizeof mi};
    GetMonitorInfoW(hm, &mi);
    s->escala = escala_de(hm);
    s->w = w;
    s->h = h;
    calcular_buffer(s);
    DWORD estilo = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = {0, 0, s->bw, s->bh};
    AdjustWindowRectExForDpi(&r, estilo, FALSE, 0, (UINT)(s->escala * 96 + 0.5));
    int vw = r.right - r.left, vh = r.bottom - r.top;
    int x = (mi.rcWork.left + mi.rcWork.right - vw) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - vh) / 2;
    wchar_t *t = a_ancho(titulo);
    s->p->hwnd = crear_hwnd(s, 0, estilo, t, x, y, vw, vh);
    free(t);
    if (!s->p->hwnd) {
        fprintf(stderr, "no pude crear la ventana (%lu)\n", GetLastError());
        free(s->p);
        s->p = NULL;
        return;
    }
    superficie_egl(s);
    ShowWindow(s->p->hwnd, SW_SHOW);
    s->configurado = 1;
    /* Como en Wayland, el primer dibujo llega desde el bucle, cuando el programa ya terminó de
     * prepararse. */
    PostMessageW(s->p->hwnd, WM_PRIMER_DIBUJO, 0, 0);
}

/* En Windows crear la ventana es barato y no hay que esperar al compositor: ocultar es destruir. */
void sup_preparar(Sup *s, const Monitor *m) { (void)s, (void)m; }
void sup_ocultar(Sup *s) { sup_destruir(s); }

void sup_destruir(Sup *s)
{
    if (!s->p) return;
    if (s->p->es) {
        eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ectx);
        eglDestroySurface(edpy, s->p->es);
    }
    if (s->p->hwnd) {
        SetWindowLongPtrW(s->p->hwnd, GWLP_USERDATA, 0); /* que DestroyWindow no llame a nadie */
        DestroyWindow(s->p->hwnd);
    }
    free(s->p);
    sup_reset_interno(s);
}

/* ---------- mensajes de las ventanas ---------- */

static uint32_t utf16_pend; /* primera mitad de un par sustituto en WM_CHAR */

static LRESULT CALLBACK proc_sup(HWND hw, UINT msg, WPARAM wp, LPARAM lp, Sup *s)
{
    double x = (short)LOWORD(lp) / s->escala, y = (short)HIWORD(lp) / s->escala;
    switch (msg) {
    case WM_MOUSEACTIVATE:
        if (s->p->popup) return MA_NOACTIVATE;
        break;
    case WM_NCHITTEST:
        if (s->p->popup && !s->recibe) return HTTRANSPARENT;
        break;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            cursor_aplicar();
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (!s->p->dentro) {
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, hw, 0};
            TrackMouseEvent(&t);
            s->p->dentro = 1;
            if (ent->enter) ent->enter(s, x, y);
        } else if (ent->motion) {
            ent->motion(s, x, y);
        }
        return 0;
    case WM_MOUSELEAVE:
        s->p->dentro = 0;
        if (ent->leave) ent->leave(s);
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        if (msg == WM_LBUTTONDOWN) SetCapture(hw);
        else ReleaseCapture();
        if (ent->button) ent->button(s, BOTON_IZQ, msg == WM_LBUTTONDOWN);
        return 0;
    case WM_MOUSEWHEEL:
        if (ent->axis) ent->axis(s, -(double)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA * 15.0);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        uint32_t t = wp == VK_BACK     ? TECLA_BORRAR
                     : wp == VK_TAB    ? TECLA_TAB
                     : wp == VK_RETURN ? ((lp >> 24) & 1 ? TECLA_ENTER_NUM : TECLA_ENTER)
                     : wp == VK_ESCAPE ? TECLA_ESC
                     : plat_ctrl() && wp >= 'A' && wp <= 'Z' ? (uint32_t)tolower((int)wp)
                                                               : 0;
        if (t && ent->tecla) {
            ent->tecla(s, t, "");
            return 0;
        }
        break;
    }
    case WM_CHAR: {
        uint32_t c = (uint32_t)wp;
        if (c >= 0xD800 && c < 0xDC00) {
            utf16_pend = c;
            return 0;
        }
        if (c >= 0xDC00 && c < 0xE000) {
            if (!utf16_pend) return 0;
            c = 0x10000 + ((utf16_pend - 0xD800) << 10) + (c - 0xDC00);
        }
        utf16_pend = 0;
        if (c < 0x20 || c == 0x7f || !ent->tecla) return 0; /* las de control van por WM_KEYDOWN */
        char u[5] = {0};
        if (c < 0x80) u[0] = (char)c;
        else if (c < 0x800) u[0] = (char)(0xC0 | c >> 6), u[1] = (char)(0x80 | (c & 0x3F));
        else if (c < 0x10000)
            u[0] = (char)(0xE0 | c >> 12), u[1] = (char)(0x80 | (c >> 6 & 0x3F)), u[2] = (char)(0x80 | (c & 0x3F));
        else
            u[0] = (char)(0xF0 | c >> 18), u[1] = (char)(0x80 | (c >> 12 & 0x3F)),
            u[2] = (char)(0x80 | (c >> 6 & 0x3F)), u[3] = (char)(0x80 | (c & 0x3F));
        ent->tecla(s, c, u);
        return 0;
    }
    case WM_CLOSE:
        s->cerrada = 1;
        return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        s->escala = LOWORD(wp) / 96.0;
        calcular_buffer(s);
        SetWindowPos(hw, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        superficie_egl(s);
        refrescar(s);
        return 0;
    }
    case WM_PRIMER_DIBUJO:
        refrescar(s);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hw, &ps);
        EndPaint(hw, &ps);
        if (s->configurado) refrescar(s); /* p. ej. al volver de minimizada */
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

/* ---------- bandeja ---------- */

static NOTIFYICONDATAW nid;
static HICON iconos[2];
static int en_pausa, hay_tray;
static wchar_t ayuda[96] = L"Mantené Shift sobre texto japonés";
static void (*accion_tray)(int);
static UINT msg_barra_nueva; /* "TaskbarCreated": explorer se reinició y hay que volver a poner el ícono */

static HICON icono_de(const uint8_t *argb, int lado)
{
    BITMAPV5HEADER bh = {.bV5Size = sizeof bh, .bV5Width = lado, .bV5Height = -lado, .bV5Planes = 1,
                         .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS, .bV5RedMask = 0x00FF0000,
                         .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF, .bV5AlphaMask = 0xFF000000};
    HDC dc = GetDC(NULL);
    void *px;
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, &px, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!color) return NULL;
    uint8_t *d = px;
    for (int i = 0; i < lado * lado; i++) { /* ARGB en orden de red → BGRA */
        d[i * 4 + 0] = argb[i * 4 + 3];
        d[i * 4 + 1] = argb[i * 4 + 2];
        d[i * 4 + 2] = argb[i * 4 + 1];
        d[i * 4 + 3] = argb[i * 4 + 0];
    }
    HBITMAP mascara = CreateBitmap(lado, lado, 1, 1, NULL);
    ICONINFO ii = {TRUE, 0, 0, mascara, color};
    HICON h = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mascara);
    return h;
}

static void tray_poner(DWORD que)
{
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.hIcon = iconos[en_pausa];
    swprintf(nid.szTip, sizeof nid.szTip / sizeof *nid.szTip, L"yomiocr: %ls", en_pausa ? L"en pausa" : ayuda);
    Shell_NotifyIconW(que, &nid);
}

int tray_iniciar(struct Fuente *f, void (*accion)(int))
{
    enum { LADO = 32 };
    static uint8_t argb[LADO * LADO * 4];
    accion_tray = accion;
    fuente_icono(f, 0x8AAD /* 読 */, LADO, 0x3b4a8cffu, argb);
    iconos[0] = icono_de(argb, LADO);
    memset(argb, 0, sizeof argb);
    fuente_icono(f, 0x8AAD, LADO, 0x55555fffu, argb);
    iconos[1] = icono_de(argb, LADO);
    nid.cbSize = sizeof nid;
    nid.hWnd = oculta;
    nid.uID = 1;
    nid.uCallbackMessage = WM_TRAY;
    tray_poner(NIM_ADD);
    hay_tray = 1;
    return 0;
}

void tray_pausado(int si)
{
    en_pausa = si;
    if (hay_tray) tray_poner(NIM_MODIFY);
}

void tray_ayuda(const char *texto)
{
    wchar_t w[96];
    if (!MultiByteToWideChar(CP_UTF8, 0, texto, -1, w, 96) || !wcscmp(w, ayuda)) return;
    wcscpy(ayuda, w);
    if (hay_tray) tray_poner(NIM_MODIFY);
}

void tray_cerrar(void)
{
    if (hay_tray) Shell_NotifyIconW(NIM_DELETE, &nid);
    hay_tray = 0;
}

static wchar_t actualizacion[96]; /* el ítem de actualizar (vacío = no está) */

void tray_actualizacion(const char *etiqueta)
{
    actualizacion[0] = 0;
    if (etiqueta) MultiByteToWideChar(CP_UTF8, 0, etiqueta, -1, actualizacion, 96);
}

void tray_aviso(const char *titulo, const char *texto)
{
    if (!hay_tray) return;
    NOTIFYICONDATAW n = nid;
    n.uFlags = NIF_INFO;
    n.dwInfoFlags = NIIF_INFO;
    MultiByteToWideChar(CP_UTF8, 0, titulo, -1, n.szInfoTitle, sizeof n.szInfoTitle / sizeof *n.szInfoTitle);
    MultiByteToWideChar(CP_UTF8, 0, texto, -1, n.szInfo, sizeof n.szInfo / sizeof *n.szInfo);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void tray_menu(void)
{
    HMENU m = CreatePopupMenu();
    if (actualizacion[0]) {
        AppendMenuW(m, MF_STRING, TRAY_ACTUALIZAR, actualizacion);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING, TRAY_CONFIG, L"Configuración…");
    AppendMenuW(m, MF_STRING, TRAY_PAUSA, en_pausa ? L"Reanudar" : L"Pausar");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, TRAY_SALIR, L"Salir");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(oculta); /* si no, el menú no se cierra al hacer clic afuera */
    int que = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, p.x, p.y, 0, oculta, NULL);
    PostMessageW(oculta, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (que && accion_tray) accion_tray(que);
}

static LRESULT CALLBACK proc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        SetWindowLongPtrW(hw, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)lp)->lpCreateParams);
        return DefWindowProcW(hw, msg, wp, lp);
    }
    Sup *s = (Sup *)GetWindowLongPtrW(hw, GWLP_USERDATA);
    if (s && s->p) return proc_sup(hw, msg, wp, lp, s);
    if (hw == oculta) {
        if (msg == WM_TRAY) {
            switch (LOWORD(lp)) {
            case WM_LBUTTONUP: if (accion_tray) accion_tray(TRAY_CONFIG); break;
            case WM_MBUTTONUP: if (accion_tray) accion_tray(TRAY_PAUSA); break;
            case WM_RBUTTONUP:
            case WM_CONTEXTMENU: tray_menu(); break;
            case NIN_BALLOONUSERCLICK: if (actualizacion[0] && accion_tray) accion_tray(TRAY_ACTUALIZAR); break;
            }
            return 0;
        }
        if (msg_barra_nueva && msg == msg_barra_nueva && hay_tray) {
            tray_poner(NIM_ADD);
            return 0;
        }
        if (msg == WM_QUERYENDSESSION) return TRUE;
        if (msg == WM_ENDSESSION && wp) {
            InterlockedExchange(&pidio_salir, 1);
            return 0;
        }
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

/* ---------- arranque ---------- */

static int iniciar_egl(void)
{
    /* YOMIOCR_ANGLE=d3d11|vulkan|gl elige con qué dibuja ANGLE (para probar; por defecto D3D11) */
    const char *qa = getenv("YOMIOCR_ANGLE");
    if (qa && *qa) {
        EGLint tipo = !strcmp(qa, "vulkan") ? EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE
                      : !strcmp(qa, "gl")   ? EGL_PLATFORM_ANGLE_TYPE_OPENGL_ANGLE
                                            : EGL_PLATFORM_ANGLE_TYPE_D3D11_ANGLE;
        const EGLint at[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE, tipo, EGL_NONE};
        PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
        edpy = gpd ? gpd(EGL_PLATFORM_ANGLE_ANGLE, EGL_DEFAULT_DISPLAY, at) : EGL_NO_DISPLAY;
    } else {
        edpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    }
    if (edpy == EGL_NO_DISPLAY || !eglInitialize(edpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "EGL (ANGLE) no inicializa (0x%x): ¿están libEGL.dll y libGLESv2.dll al lado?\n",
                eglGetError());
        return -1;
    }
    const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLint n;
    if (!eglChooseConfig(edpy, attrs, &ecfg, 1, &n) || n < 1 ||
        !(ectx = eglCreateContext(edpy, ecfg, EGL_NO_CONTEXT, ctx_attrs))) {
        fprintf(stderr, "EGL: sin config/contexto GLES2 con alfa\n");
        return -1;
    }
    /* ¿Presenta por DirectComposition? Se prueba con una ventana que nunca se muestra. */
    const char *ext = eglQueryString(edpy, EGL_EXTENSIONS);
    if (ext && strstr(ext, "EGL_ANGLE_direct_composition") && !getenv("YOMIOCR_SIN_DCOMP")) {
        HWND w = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW, L"yomiocr", L"", WS_POPUP, 0, 0, 8, 8,
                                 NULL, NULL, inst, NULL);
        const EGLint dc[] = {EGL_DIRECT_COMPOSITION_ANGLE, EGL_TRUE, EGL_NONE};
        EGLSurface es = w ? eglCreateWindowSurface(edpy, ecfg, (EGLNativeWindowType)w, dc) : EGL_NO_SURFACE;
        dcomp = es != EGL_NO_SURFACE;
        if (dcomp) eglDestroySurface(edpy, es);
        if (w) DestroyWindow(w);
    }
    const char *r = eglQueryString(edpy, EGL_VERSION);
    fprintf(stderr, "EGL %s; popup %s\n", r ? r : "?",
            dcomp ? "con DirectComposition (transparente)" : "opaco (sin DirectComposition)");
    return 0;
}

int plat_iniciar(const PlatEntrada *e)
{
    ent = e;
    inst = GetModuleHandleW(NULL);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); /* por si el manifiesto no */
    if (!despertar) despertar = CreateEventW(NULL, FALSE, FALSE, NULL);
    WNDCLASSEXW wc = {.cbSize = sizeof wc, .lpfnWndProc = proc, .hInstance = inst, .lpszClassName = L"yomiocr",
                      .hCursor = NULL, .hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1))};
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return -1;
    oculta = CreateWindowExW(WS_EX_TOOLWINDOW, L"yomiocr", L"yomiocr", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    msg_barra_nueva = RegisterWindowMessageW(L"TaskbarCreated");
    return iniciar_egl();
}

void plat_vaciar(void) {}

void plat_sincronizar(void)
{
    /* El popup no sale en la captura (WDA_EXCLUDEFROMCAPTURE); si eso no anduvo, esperar a que el
     * compositor arme un cuadro sin él. */
    if (!excluir_captura) DwmFlush();
}

void plat_explicar_error(void) {}

/* ---------- timers ---------- */

static struct {
    double prox; /* 0 = apagado */
    int periodo;
} timers[16];

void plat_timer(int id, int primera_ms, int periodo_ms)
{
    if (id < 0 || id >= 16) return;
    timers[id].prox = primera_ms > 0 ? plat_ms() + primera_ms : 0;
    timers[id].periodo = periodo_ms;
}

/* ---------- la tecla para buscar, global ---------- */

/* Hook de teclado de bajo nivel; el de mouse solo si se eligió un botón lateral (ve cada movimiento). */
static HHOOK gancho, gancho_raton;
static int tecla_cual, apretada[2], tecla_cambio;
static const DWORD vks[][3] = { /* izquierda, derecha, la de GetAsyncKeyState */
    [BUSCAR_SHIFT] = {VK_LSHIFT, VK_RSHIFT, VK_SHIFT},
    [BUSCAR_CTRL] = {VK_LCONTROL, VK_RCONTROL, VK_CONTROL},
    [BUSCAR_ALT] = {VK_LMENU, VK_RMENU, VK_MENU},
    [BUSCAR_RATON_ATRAS] = {0, 0, VK_XBUTTON1},
    [BUSCAR_RATON_ADELANTE] = {0, 0, VK_XBUTTON2},
};

static LRESULT CALLBACK teclado(int c, WPARAM wp, LPARAM lp)
{
    if (c == HC_ACTION && tecla_cual < BUSCAR_RATON_ATRAS) {
        const KBDLLHOOKSTRUCT *k = (const KBDLLHOOKSTRUCT *)lp;
        int abajo = !(k->flags & LLKHF_UP);
        DWORD vk = k->vkCode;
        /* algunos teclados mandan la genérica: la extendida es la derecha (salvo Shift, que no la marca) */
        if (vk == VK_SHIFT) vk = VK_LSHIFT;
        else if (vk == VK_CONTROL) vk = k->flags & LLKHF_EXTENDED ? VK_RCONTROL : VK_LCONTROL;
        else if (vk == VK_MENU) vk = k->flags & LLKHF_EXTENDED ? VK_RMENU : VK_LMENU;
        if (vk == vks[tecla_cual][0]) apretada[0] = abajo, tecla_cambio = 1;
        else if (vk == vks[tecla_cual][1]) apretada[1] = abajo, tecla_cambio = 1;
    }
    return CallNextHookEx(gancho, c, wp, lp);
}

static LRESULT CALLBACK raton(int c, WPARAM wp, LPARAM lp)
{
    if (c == HC_ACTION && (wp == WM_XBUTTONDOWN || wp == WM_XBUTTONUP)) {
        const MSLLHOOKSTRUCT *m = (const MSLLHOOKSTRUCT *)lp;
        int boton = HIWORD(m->mouseData) == XBUTTON1 ? BUSCAR_RATON_ATRAS : BUSCAR_RATON_ADELANTE;
        if (boton == tecla_cual) apretada[0] = wp == WM_XBUTTONDOWN, tecla_cambio = 1;
    }
    return CallNextHookEx(gancho_raton, c, wp, lp);
}

static void poner_raton(void)
{
    int quiere = gancho && tecla_cual >= BUSCAR_RATON_ATRAS;
    if (quiere && !gancho_raton) {
        gancho_raton = SetWindowsHookExW(WH_MOUSE_LL, raton, inst, 0);
        if (!gancho_raton) fprintf(stderr, "no pude poner el hook de mouse (%lu)\n", GetLastError());
    } else if (!quiere && gancho_raton) {
        UnhookWindowsHookEx(gancho_raton);
        gancho_raton = NULL;
    }
}

void plat_tecla_buscar(int cual)
{
    if (cual < 0 || cual > BUSCAR_RATON_ADELANTE) cual = BUSCAR_SHIFT;
    if (cual == tecla_cual) return;
    tecla_cual = cual;
    apretada[0] = apretada[1] = 0;
    poner_raton();
}

int plat_shift_iniciar(int verbose)
{
    gancho = SetWindowsHookExW(WH_KEYBOARD_LL, teclado, inst, 0);
    if (!gancho) {
        fprintf(stderr, "no pude poner el hook de teclado (%lu)\n", GetLastError());
        return -1;
    }
    poner_raton();
    if (verbose) fprintf(stderr, "tecla: hook de bajo nivel\n");
    return 0;
}

int plat_shift(void) { return apretada[0] || apretada[1]; }

/* ---------- procesos ---------- */

static struct {
    HANDLE proc, hilo, lect;
    CRITICAL_SECTION cs;
    char *buf;
    size_t n, cap;
    int fin_leido;    /* el hilo lector vio el final del caño */
    int codigo_falso; /* no se pudo lanzar: avisar este código (127) en el próximo plat_esperar */
    void (*salida)(const char *, size_t);
    void (*fin)(int);
} hijo;

static DWORD WINAPI leer_hijo(void *u)
{
    (void)u;
    char tmp[4096];
    DWORD k;
    while (ReadFile(hijo.lect, tmp, sizeof tmp, &k, NULL) && k > 0) {
        EnterCriticalSection(&hijo.cs);
        if (hijo.n + k > hijo.cap) {
            size_t nc = (hijo.n + k) * 2;
            char *nb = realloc(hijo.buf, nc);
            if (nb) hijo.buf = nb, hijo.cap = nc;
        }
        if (hijo.n + k <= hijo.cap) memcpy(hijo.buf + hijo.n, tmp, k), hijo.n += k;
        LeaveCriticalSection(&hijo.cs);
        SetEvent(despertar);
    }
    EnterCriticalSection(&hijo.cs);
    hijo.fin_leido = 1;
    LeaveCriticalSection(&hijo.cs);
    SetEvent(despertar);
    return 0;
}

/* Línea de comandos con las comillas como las desarma CommandLineToArgvW. */
static wchar_t *linea_de(const char *const argv[])
{
    size_t cap = 16;
    for (int i = 0; argv[i]; i++) cap += strlen(argv[i]) * 2 + 3;
    char *l = malloc(cap), *p = l;
    for (int i = 0; argv[i]; i++) {
        if (i) *p++ = ' ';
        *p++ = '"';
        int barras = 0;
        for (const char *c = argv[i]; *c; c++) {
            if (*c == '\\') {
                barras++;
            } else {
                if (*c == '"') for (int b = 0; b <= barras; b++) *p++ = '\\';
                barras = 0;
            }
            *p++ = *c;
        }
        for (int b = 0; b < barras; b++) *p++ = '\\'; /* antes de la comilla de cierre */
        *p++ = '"';
    }
    *p = 0;
    wchar_t *w = a_ancho(l);
    free(l);
    return w;
}

int plat_proceso(const char *const argv[], void (*salida)(const char *, size_t), void (*fin)(int))
{
    static int cs_lista;
    if (!cs_lista) InitializeCriticalSection(&hijo.cs), cs_lista = 1;
    if (hijo.proc || hijo.codigo_falso) return -1;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE esc;
    if (!CreatePipe(&hijo.lect, &esc, &sa, 0)) return -1;
    SetHandleInformation(hijo.lect, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = nul, .hStdOutput = esc,
                       .hStdError = esc};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = linea_de(argv);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    DWORD e = GetLastError();
    free(cmd);
    CloseHandle(esc);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    hijo.salida = salida;
    hijo.fin = fin;
    hijo.n = 0;
    hijo.fin_leido = 0;
    if (!ok) {
        CloseHandle(hijo.lect);
        hijo.lect = NULL;
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) return -1;
        hijo.codigo_falso = 127; /* como execvp en Linux: el programa no está */
        SetEvent(despertar);
        return 0;
    }
    CloseHandle(pi.hThread);
    hijo.proc = pi.hProcess;
    hijo.hilo = CreateThread(NULL, 0, leer_hijo, NULL, 0, NULL);
    return 0;
}

static void hijo_limpiar(void)
{
    if (hijo.hilo) {
        WaitForSingleObject(hijo.hilo, 2000);
        CloseHandle(hijo.hilo);
    }
    if (hijo.lect) CloseHandle(hijo.lect);
    if (hijo.proc) CloseHandle(hijo.proc);
    hijo.hilo = hijo.lect = hijo.proc = NULL;
    hijo.n = 0;
}

void plat_proceso_matar(void)
{
    hijo.codigo_falso = 0;
    if (!hijo.proc) return;
    TerminateProcess(hijo.proc, 1);
    WaitForSingleObject(hijo.proc, 2000);
    hijo_limpiar(); /* al morir se cierra el caño y el hilo lector termina */
}

static void hijo_atender(void)
{
    if (hijo.codigo_falso) {
        int c = hijo.codigo_falso;
        hijo.codigo_falso = 0;
        if (hijo.fin) hijo.fin(c);
        return;
    }
    if (!hijo.proc) return;
    EnterCriticalSection(&hijo.cs);
    size_t n = hijo.n;
    char *copia = n ? malloc(n) : NULL;
    if (copia) memcpy(copia, hijo.buf, n);
    hijo.n = 0;
    int termino = hijo.fin_leido;
    LeaveCriticalSection(&hijo.cs);
    if (copia && hijo.salida) hijo.salida(copia, n);
    free(copia);
    if (termino && WaitForSingleObject(hijo.proc, 0) == WAIT_OBJECT_0) {
        DWORD c = 1;
        GetExitCodeProcess(hijo.proc, &c);
        void (*fin)(int) = hijo.fin;
        hijo_limpiar();
        if (fin) fin((int)c);
    }
}

void plat_lanzar(const char *const argv[])
{
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    wchar_t *cmd = linea_de(argv);
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    free(cmd);
}

void plat_abrir_url(const char *url)
{
    wchar_t *w = a_ancho(url);
    if (w) ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    free(w);
}

/* ---------- HTTPS: WinHTTP en un hilo; el resultado se entrega desde plat_esperar ---------- */

static struct {
    HANDLE hilo;
    wchar_t *url, *archivo;
    char *buf;
    size_t n;
    int estado;
    volatile LONG listo; /* el hilo terminó */
    void (*fin)(int, const char *, size_t);
} red;

static DWORD WINAPI red_hilo(LPVOID x)
{
    (void)x;
    int estado = -1;
    HINTERNET ses = NULL, con = NULL, req = NULL;
    HANDLE f = INVALID_HANDLE_VALUE;
    wchar_t host[256], ruta[2048];
    URL_COMPONENTSW u = {.dwStructSize = sizeof u, .lpszHostName = host, .dwHostNameLength = 256,
                         .lpszUrlPath = ruta, .dwUrlPathLength = 2048, .dwExtraInfoLength = (DWORD)-1};
    wchar_t ua[64];
    swprintf(ua, 64, L"yomiocr/%hs", YOMI_VERSION);
    if (!WinHttpCrackUrl(red.url, 0, 0, &u)) goto fin;
    if (u.dwExtraInfoLength && u.lpszExtraInfo) /* "?per_page=20" va con la ruta */
        wcsncat(ruta, u.lpszExtraInfo, 2047 - wcslen(ruta));
    ses = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) /* antes de Windows 8.1 no existe AUTOMATIC_PROXY */
        ses = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) goto fin;
    WinHttpSetTimeouts(ses, 15000, 15000, 30000, 60000);
    if (!(con = WinHttpConnect(ses, host, u.nPort, 0))) goto fin;
    req = WinHttpOpenRequest(con, L"GET", ruta, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                             u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!req || !WinHttpSendRequest(req, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, NULL, 0, 0, 0) ||
        !WinHttpReceiveResponse(req, NULL)) /* las redirecciones (los assets van a otro host) las sigue solo */
        goto fin;
    DWORD codigo = 0, tam = sizeof codigo;
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &codigo, &tam, NULL))
        goto fin;
    if (red.archivo) {
        f = CreateFileW(red.archivo, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) goto fin;
    }
    size_t cap = 0;
    for (;;) {
        char tmp[65536];
        DWORD leidos = 0;
        if (!WinHttpReadData(req, tmp, sizeof tmp, &leidos)) goto fin;
        if (!leidos) break;
        if (f != INVALID_HANDLE_VALUE) {
            DWORD esc;
            if (!WriteFile(f, tmp, leidos, &esc, NULL) || esc != leidos) goto fin;
            continue;
        }
        if (red.n + leidos + 1 > cap) {
            size_t c = cap ? cap * 2 : 131072;
            while (c < red.n + leidos + 1) c *= 2;
            char *b = realloc(red.buf, c);
            if (!b) goto fin;
            red.buf = b, cap = c;
        }
        memcpy(red.buf + red.n, tmp, leidos);
        red.n += leidos;
    }
    if (red.buf) red.buf[red.n] = 0;
    estado = (int)codigo;
fin:
    if (f != INVALID_HANDLE_VALUE) {
        CloseHandle(f);
        if (estado != 200) DeleteFileW(red.archivo);
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    red.estado = estado;
    InterlockedExchange(&red.listo, 1);
    SetEvent(despertar);
    return 0;
}

int plat_https(const char *url, const char *archivo, void (*listo)(int, const char *, size_t))
{
    if (red.hilo) return -1;
    free(red.url), free(red.archivo), free(red.buf);
    red.url = a_ancho(url);
    red.archivo = archivo ? a_ancho(archivo) : NULL;
    red.buf = NULL;
    red.n = 0;
    red.listo = 0;
    red.fin = listo;
    if (!red.url || (archivo && !red.archivo)) return -1;
    red.hilo = CreateThread(NULL, 0, red_hilo, NULL, 0, NULL);
    return red.hilo ? 0 : -1;
}

static void red_atender(void)
{
    if (!red.hilo || !red.listo) return;
    WaitForSingleObject(red.hilo, INFINITE);
    CloseHandle(red.hilo);
    red.hilo = NULL;
    if (red.fin) red.fin(red.estado, red.archivo ? NULL : red.buf, red.archivo ? 0 : red.n);
}

/* ---------- selector de archivos ---------- */

static void (*elegido_listo)(const char *, const char *);
static char *elegido; /* ruta elegida, para entregar desde plat_esperar */

int plat_elegir_archivo(const char *titulo, const char *filtro_nombre, const char *patron,
                        void (*listo)(const char *ruta, const char *err), char *err, size_t cap)
{
    (void)err; (void)cap;
    /* filtro: "nombre\0patrón\0Todos los archivos\0*.*\0\0" */
    char f[512];
    int n = snprintf(f, sizeof f, "%s%c%s%cTodos los archivos%c*.*%c", filtro_nombre, 0, patron, 0, 0, 0);
    wchar_t wf[512];
    int nw = MultiByteToWideChar(CP_UTF8, 0, f, n + 1, wf, 511);
    wf[nw > 0 ? nw : 0] = 0;
    wchar_t ruta[4096] = L"", *wt = a_ancho(titulo);
    OPENFILENAMEW of = {.lStructSize = sizeof of, .hwndOwner = GetActiveWindow(), .lpstrFilter = wf,
                        .lpstrFile = ruta, .nMaxFile = 4096, .lpstrTitle = wt,
                        .Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER};
    BOOL ok = GetOpenFileNameW(&of); /* modal: mientras está abierto, el resto espera */
    free(wt);
    if (ok) {
        free(elegido);
        elegido = a_utf8(ruta);
        elegido_listo = listo;
        SetEvent(despertar);
    }
    return 0;
}

void plat_elegir_cerrar(void)
{
    free(elegido);
    elegido = NULL;
}

/* ---------- portapapeles ---------- */

static int abrir_portapapeles(void)
{
    for (int i = 0; i < 10; i++) { /* otro programa puede tenerlo abierto un instante */
        if (OpenClipboard(oculta)) return 0;
        Sleep(10);
    }
    return -1;
}

int plat_copiar(const char *texto)
{
    wchar_t *w = a_ancho(texto);
    if (!w) return -1;
    size_t n = (wcslen(w) + 1) * sizeof *w;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    int r = -1;
    if (g && !abrir_portapapeles()) {
        memcpy(GlobalLock(g), w, n);
        GlobalUnlock(g);
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, g)) r = 0, g = NULL; /* ahora es del portapapeles */
        CloseClipboard();
    }
    if (g) GlobalFree(g);
    free(w);
    return r;
}

size_t plat_pegar(char *buf, size_t cap)
{
    size_t n = 0;
    if (abrir_portapapeles()) return 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *w = h ? GlobalLock(h) : NULL;
    if (w) {
        char *u = a_utf8(w);
        if (u) {
            n = strlen(u);
            if (n > cap) n = cap;
            memcpy(buf, u, n);
            free(u);
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    return n;
}

/* ---------- el bucle ---------- */

int plat_esperar(int max_ms)
{
    double ahora = plat_ms();
    DWORD espera = max_ms < 0 ? INFINITE : (DWORD)max_ms;
    for (int i = 0; i < 16; i++)
        if (timers[i].prox > 0) {
            double falta = timers[i].prox - ahora;
            DWORD f = falta <= 0 ? 0 : (DWORD)ceil(falta);
            if (f < espera) espera = f;
        }
    if (pidio_salir || elegido || hijo.codigo_falso) espera = 0;
    MsgWaitForMultipleObjectsEx(1, &despertar, espera, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

    tecla_cambio = 0;
    MSG m;
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) { /* acá también corre el hook de teclado */
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    /* Si el hook se perdió algo (Windows lo saca si tarda, o el foco está en un programa con más
     * privilegios), lo que diga el estado del teclado. */
    if (!tecla_cambio && gancho && plat_shift() && !(GetAsyncKeyState((int)vks[tecla_cual][2]) & 0x8000))
        apretada[0] = apretada[1] = 0;

    if (elegido) {
        char *r = elegido;
        elegido = NULL;
        if (elegido_listo) elegido_listo(r, NULL);
        free(r);
    }
    hijo_atender();
    red_atender();

    int venc = 0;
    ahora = plat_ms();
    for (int i = 0; i < 16; i++)
        if (timers[i].prox > 0 && ahora >= timers[i].prox) {
            venc |= 1 << i;
            timers[i].prox = timers[i].periodo > 0 ? ahora + timers[i].periodo : 0;
        }
    if (pidio_salir) venc |= PLAT_SALIR;
    return venc;
}

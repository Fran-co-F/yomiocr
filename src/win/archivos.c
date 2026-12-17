// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Windows: rutas, archivos mapeados, instancia única, fuentes y sockets. Las rutas van en UTF-8:
 * el manifiesto (yomiocr.manifest) pone la página de códigos del proceso en UTF-8, así fopen,
 * opendir y las funciones ...A de Win32 las entienden tal cual.
 */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>

#include <direct.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plat.h"

const char *plat_ejecutable(void)
{
    static char r[MAX_PATH * 3];
    if (!r[0]) GetModuleFileNameA(NULL, r, sizeof r);
    return r;
}

/* Variable de entorno pasada a UTF-8 (las ...A dependen de la página de códigos). */
static const char *entorno(const wchar_t *var, char *r, size_t cap)
{
    const wchar_t *v = _wgetenv(var);
    if (!v || !WideCharToMultiByte(CP_UTF8, 0, v, -1, r, (int)cap, NULL, NULL)) r[0] = 0;
    for (char *c = r; *c; c++)
        if (*c == '\\') *c = '/'; /* las rutas se arman con '/', que Windows también acepta */
    return r;
}

const char *plat_home(void)
{
    static char r[1024];
    return r[0] ? r : entorno(L"USERPROFILE", r, sizeof r);
}

const char *plat_dir_config(void)
{
    static char r[1024];
    return r[0] ? r : entorno(L"APPDATA", r, sizeof r);
}

const char *plat_dir_datos(void)
{
    static char r[1024];
    return r[0] ? r : entorno(L"LOCALAPPDATA", r, sizeof r);
}

static HANDLE instancia; /* el mutex de "yomiocr" */

int plat_una_instancia(const char *nombre)
{
    char n[128];
    snprintf(n, sizeof n, "Local\\yomiocr-%s", nombre);
    HANDLE m = CreateMutexA(NULL, TRUE, n); /* se suelta solo al terminar el proceso */
    if (!m || GetLastError() == ERROR_ALREADY_EXISTS) return -1;
    if (!strcmp(nombre, "yomiocr")) instancia = m;
    return 0;
}

void plat_soltar_instancia(void)
{
    if (!instancia) return;
    ReleaseMutex(instancia);
    CloseHandle(instancia);
    instancia = NULL;
}

const char *plat_dir_temp(void)
{
    static char r[MAX_PATH * 3];
    if (!r[0]) {
        wchar_t w[MAX_PATH + 1];
        DWORD n = GetTempPathW(MAX_PATH + 1, w);
        if (n && n <= MAX_PATH) {
            if (w[n - 1] == L'\\') w[n - 1] = 0; /* sin la barra final */
            WideCharToMultiByte(CP_UTF8, 0, w, -1, r, sizeof r, NULL, NULL);
        }
        if (!r[0]) snprintf(r, sizeof r, "%s", plat_dir_datos());
    }
    return r;
}

const void *plat_mapear(const char *ruta, size_t *tam)
{
    HANDLE f = CreateFileA(ruta, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "%s: no se puede abrir (%lu)\n", ruta, GetLastError());
        return NULL;
    }
    LARGE_INTEGER t;
    void *p = NULL;
    if (GetFileSizeEx(f, &t) && t.QuadPart > 0) {
        HANDLE m = CreateFileMappingA(f, NULL, PAGE_READONLY, 0, 0, NULL);
        if (m) {
            p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
            CloseHandle(m); /* la vista mantiene vivo el mapeo */
        }
    }
    CloseHandle(f);
    if (p) *tam = (size_t)t.QuadPart;
    return p;
}

void plat_desmapear(const void *p, size_t tam)
{
    (void)tam;
    if (p) UnmapViewOfFile(p);
}

int plat_mkdir(const char *ruta) { return _mkdir(ruta); }

int plat_renombrar(const char *de, const char *a)
{
    return MoveFileExA(de, a, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
}

long long plat_mtime_ns(const char *ruta)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(ruta, GetFileExInfoStandard, &d)) return 0;
    ULARGE_INTEGER u = {.LowPart = d.ftLastWriteTime.dwLowDateTime, .HighPart = d.ftLastWriteTime.dwHighDateTime};
    return (long long)u.QuadPart * 100; /* unidades de 100 ns */
}

/* ---------- fuentes ---------- */

static int existe(const char *r) { return GetFileAttributesA(r) != INVALID_FILE_ATTRIBUTES; }

/* Busca en las fuentes registradas (las del sistema y las del usuario) una cuyo nombre empiece con
 * la familia pedida: "Noto Sans CJK JP" encuentra "Noto Sans CJK JP Regular (OpenType)". */
static int registrada(const char *familia, char *ruta, size_t cap)
{
    static const struct {
        HKEY raiz;
        const char *clave;
    } donde[] = {
        {HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts"},
        {HKEY_CURRENT_USER, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts"},
    };
    size_t lf = strlen(familia);
    for (int i = 0; i < 2; i++) {
        HKEY k;
        if (RegOpenKeyExA(donde[i].raiz, donde[i].clave, 0, KEY_READ, &k)) continue;
        char nombre[512], valor[1024];
        int hallado = 0;
        for (DWORD j = 0;; j++) {
            DWORD ln = sizeof nombre, lv = sizeof valor - 1, tipo;
            if (RegEnumValueA(k, j, nombre, &ln, NULL, &tipo, (BYTE *)valor, &lv)) break;
            if (tipo != REG_SZ || _strnicmp(nombre, familia, lf)) continue;
            valor[lv] = 0;
            if (strchr(valor, '\\') || strchr(valor, '/')) snprintf(ruta, cap, "%s", valor); /* ruta completa */
            else {
                char win[MAX_PATH];
                GetWindowsDirectoryA(win, sizeof win);
                snprintf(ruta, cap, "%s\\Fonts\\%s", win, valor);
            }
            hallado = existe(ruta);
            if (hallado) break;
        }
        RegCloseKey(k);
        if (hallado) return 1;
    }
    return 0;
}

int plat_fuente(const char *patron, char *ruta, size_t cap, int *indice)
{
    *indice = 0;
    if (existe(patron)) {
        snprintf(ruta, cap, "%s", patron);
        return 0;
    }
    char familia[256];
    snprintf(familia, sizeof familia, "%s", patron);
    familia[strcspn(familia, ":-")] = 0; /* "Noto Sans CJK JP:style=Bold" → la familia */
    if (registrada(familia, ruta, cap)) return 0;
    /* Lo que trae Windows en japonés, de mejor a peor para leer en pantalla. */
    static const char *const japonesas[] = {"Yu Gothic UI", "Yu Gothic", "Meiryo", "MS Gothic", "Noto Sans JP"};
    for (size_t i = 0; i < sizeof japonesas / sizeof *japonesas; i++)
        if (registrada(japonesas[i], ruta, cap)) return 0;
    char win[MAX_PATH];
    GetWindowsDirectoryA(win, sizeof win);
    static const char *const archivos[] = {"YuGothM.ttc", "meiryo.ttc", "msgothic.ttc"};
    for (size_t i = 0; i < sizeof archivos / sizeof *archivos; i++) {
        snprintf(ruta, cap, "%s\\Fonts\\%s", win, archivos[i]);
        if (existe(ruta)) return 0;
    }
    return -1;
}

/* ---------- red ---------- */

static void winsock(void)
{
    static int listo;
    if (listo) return;
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    listo = 1;
}

long long plat_tcp_conectar(const char *ip, int puerto, int tope_ms)
{
    winsock();
    struct sockaddr_in dir = {.sin_family = AF_INET, .sin_port = htons((u_short)puerto)};
    if (inet_pton(AF_INET, ip, &dir.sin_addr) != 1) return -2;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return -1;
    /* Sin esto, conectar a un puerto cerrado de localhost tarda ~2 s: Windows reintenta el SYN
     * aunque le contesten RST. Así "Anki no está abierto" sale al instante. */
    TCP_INITIAL_RTO_PARAMETERS rto = {TCP_INITIAL_RTO_UNSPECIFIED_RTT, TCP_INITIAL_RTO_NO_SYN_RETRANSMISSIONS};
    DWORD nada;
    WSAIoctl(s, SIO_TCP_INITIAL_RTO, &rto, sizeof rto, NULL, 0, &nada, NULL, NULL);
    DWORD to = (DWORD)tope_ms;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&to, sizeof to);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof to);
    /* connect no respeta SO_SNDTIMEO en Windows: no bloqueante + select */
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    int r = connect(s, (struct sockaddr *)&dir, sizeof dir);
    if (r == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set w, e;
        FD_ZERO(&w);
        FD_ZERO(&e);
        FD_SET(s, &w);
        FD_SET(s, &e);
        struct timeval tv = {tope_ms / 1000, (tope_ms % 1000) * 1000};
        r = select(0, NULL, &w, &e, &tv) == 1 && FD_ISSET(s, &w) ? 0 : SOCKET_ERROR;
    }
    nb = 0;
    ioctlsocket(s, FIONBIO, &nb);
    if (r == SOCKET_ERROR) {
        closesocket(s);
        return -1;
    }
    return (long long)s;
}

int plat_tcp_enviar(long long s, const void *datos, size_t n)
{
    const char *b = datos;
    for (size_t enviado = 0; enviado < n;) {
        int w = send((SOCKET)s, b + enviado, (int)(n - enviado > 1 << 30 ? 1 << 30 : n - enviado), 0);
        if (w <= 0) return -1;
        enviado += (size_t)w;
    }
    return 0;
}

long plat_tcp_recibir(long long s, void *buf, size_t cap)
{
    int k = recv((SOCKET)s, buf, (int)(cap > 1 << 30 ? 1 << 30 : cap), 0);
    if (k >= 0) return k;
    return WSAGetLastError() == WSAETIMEDOUT ? -2 : -1;
}

void plat_tcp_cerrar(long long s)
{
    if (s >= 0) closesocket((SOCKET)s);
}

// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Captura en Windows. Primero DXGI Desktop Duplication: la GPU ya tiene la imagen compuesta del
 * monitor; se copia solo la zona pedida a una textura de lectura (unos pocos ms, y anda con juegos
 * en pantalla completa sin bordes). Desktop Duplication solo entrega un cuadro cuando la pantalla
 * cambió, así que se guarda una copia del último. Si no hay (Wine, escritorio remoto, monitor
 * rotado), GDI: BitBlt desde la pantalla.
 */
#define COBJMACROS
#define INITGUID /* los IID_... se definen acá */
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_5.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plat.h"

static struct {
    char monitor[32];
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIOutputDuplication *dup;
    ID3D11Texture2D *ultimo; /* copia del último cuadro (en la GPU) */
    int w, h, hay;
    int fallo; /* este monitor no se puede duplicar: GDI */
} d;

static void soltar(void)
{
    if (d.ultimo) ID3D11Texture2D_Release(d.ultimo);
    if (d.dup) IDXGIOutputDuplication_Release(d.dup);
    if (d.ctx) ID3D11DeviceContext_Release(d.ctx);
    if (d.dev) ID3D11Device_Release(d.dev);
    d.ultimo = NULL;
    d.dup = NULL;
    d.ctx = NULL;
    d.dev = NULL;
    d.hay = 0;
}

/* Busca la salida DXGI del monitor (por el nombre de GDI, "\\.\DISPLAY1") y la duplica. */
static int preparar(const Monitor *m)
{
    if (d.dup && !strcmp(d.monitor, m->nombre)) return 0;
    if (d.fallo && !strcmp(d.monitor, m->nombre)) return -1;
    soltar();
    snprintf(d.monitor, sizeof d.monitor, "%s", m->nombre);
    d.fallo = 1;
    IDXGIFactory1 *fab;
    if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fab))) return -1;
    IDXGIAdapter1 *ad;
    IDXGIOutput *sal = NULL;
    IDXGIAdapter1 *ad_sal = NULL;
    for (UINT i = 0; !sal && IDXGIFactory1_EnumAdapters1(fab, i, &ad) == S_OK; i++) {
        IDXGIOutput *o;
        for (UINT j = 0; !sal && IDXGIAdapter1_EnumOutputs(ad, j, &o) == S_OK; j++) {
            DXGI_OUTPUT_DESC od;
            char n[64];
            IDXGIOutput_GetDesc(o, &od);
            WideCharToMultiByte(CP_UTF8, 0, od.DeviceName, -1, n, sizeof n, NULL, NULL);
            if (!strcmp(n, m->nombre) && od.Rotation <= DXGI_MODE_ROTATION_IDENTITY) {
                sal = o;
                ad_sal = ad;
                IDXGIAdapter1_AddRef(ad);
            } else {
                IDXGIOutput_Release(o);
            }
        }
        IDXGIAdapter1_Release(ad);
    }
    IDXGIFactory1_Release(fab);
    if (!sal) return -1;
    HRESULT hr = D3D11CreateDevice((IDXGIAdapter *)ad_sal, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, NULL, 0,
                                   D3D11_SDK_VERSION, &d.dev, NULL, &d.ctx);
    IDXGIAdapter1_Release(ad_sal);
    if (SUCCEEDED(hr)) {
        /* Con conciencia de DPI por monitor hace falta DuplicateOutput1 (Windows 10+). */
        IDXGIOutput5 *s5;
        if (SUCCEEDED(IDXGIOutput_QueryInterface(sal, &IID_IDXGIOutput5, (void **)&s5))) {
            DXGI_FORMAT f[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
            hr = IDXGIOutput5_DuplicateOutput1(s5, (IUnknown *)d.dev, 0, 1, f, &d.dup);
            IDXGIOutput5_Release(s5);
        } else {
            IDXGIOutput1 *s1;
            hr = IDXGIOutput_QueryInterface(sal, &IID_IDXGIOutput1, (void **)&s1);
            if (SUCCEEDED(hr)) {
                hr = IDXGIOutput1_DuplicateOutput(s1, (IUnknown *)d.dev, &d.dup);
                IDXGIOutput1_Release(s1);
            }
        }
    }
    IDXGIOutput_Release(sal);
    if (FAILED(hr) || !d.dup) {
        fprintf(stderr, "Desktop Duplication no anda en %s (0x%08lx): uso GDI\n", m->nombre, (unsigned long)hr);
        soltar();
        return -1;
    }
    d.fallo = 0;
    return 0;
}

/* Trae el cuadro nuevo si hay; si no, queda el último guardado. */
static int actualizar(void)
{
    for (int intento = 0; intento < 2; intento++) {
        DXGI_OUTDUPL_FRAME_INFO info;
        IDXGIResource *rec = NULL;
        /* El primer cuadro tarda un poco en llegar; después, si no hay nada nuevo, sirve el viejo. */
        HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(d.dup, d.hay ? 0 : 200, &info, &rec);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return d.hay ? 0 : -1;
        if (hr == DXGI_ERROR_ACCESS_LOST) { /* cambio de modo, pantalla completa exclusiva, UAC... */
            Monitor m = {0};
            snprintf(m.nombre, sizeof m.nombre, "%s", d.monitor);
            soltar();
            if (preparar(&m)) return -1;
            continue;
        }
        if (FAILED(hr)) return -1;
        ID3D11Texture2D *tex;
        if (SUCCEEDED(IDXGIResource_QueryInterface(rec, &IID_ID3D11Texture2D, (void **)&tex))) {
            D3D11_TEXTURE2D_DESC td;
            ID3D11Texture2D_GetDesc(tex, &td);
            if (!d.ultimo || (int)td.Width != d.w || (int)td.Height != d.h) {
                if (d.ultimo) ID3D11Texture2D_Release(d.ultimo);
                d.ultimo = NULL;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = 0;
                td.CPUAccessFlags = 0;
                td.MiscFlags = 0;
                td.MipLevels = td.ArraySize = 1;
                td.SampleDesc.Count = 1;
                td.SampleDesc.Quality = 0;
                ID3D11Device_CreateTexture2D(d.dev, &td, NULL, &d.ultimo);
                d.w = (int)td.Width;
                d.h = (int)td.Height;
            }
            if (d.ultimo) {
                ID3D11DeviceContext_CopyResource(d.ctx, (ID3D11Resource *)d.ultimo, (ID3D11Resource *)tex);
                d.hay = 1;
            }
            ID3D11Texture2D_Release(tex);
        }
        IDXGIResource_Release(rec);
        IDXGIOutputDuplication_ReleaseFrame(d.dup);
        return d.hay ? 0 : -1;
    }
    return -1;
}

static int por_dxgi(const Monitor *m, int x, int y, int w, int h, Imagen *im)
{
    if (preparar(m) || actualizar()) return -1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + w > d.w) w = d.w - x;
    if (y + h > d.h) h = d.h - y;
    if (w <= 0 || h <= 0) return -1;
    D3D11_TEXTURE2D_DESC td = {.Width = (UINT)w, .Height = (UINT)h, .MipLevels = 1, .ArraySize = 1,
                               .Format = DXGI_FORMAT_B8G8R8A8_UNORM, .SampleDesc = {1, 0},
                               .Usage = D3D11_USAGE_STAGING, .CPUAccessFlags = D3D11_CPU_ACCESS_READ};
    ID3D11Texture2D *lect;
    if (FAILED(ID3D11Device_CreateTexture2D(d.dev, &td, NULL, &lect))) return -1;
    D3D11_BOX caja = {(UINT)x, (UINT)y, 0, (UINT)(x + w), (UINT)(y + h), 1};
    ID3D11DeviceContext_CopySubresourceRegion(d.ctx, (ID3D11Resource *)lect, 0, 0, 0, 0, (ID3D11Resource *)d.ultimo,
                                              0, &caja);
    D3D11_MAPPED_SUBRESOURCE mp;
    int r = -1;
    if (SUCCEEDED(ID3D11DeviceContext_Map(d.ctx, (ID3D11Resource *)lect, 0, D3D11_MAP_READ, 0, &mp))) {
        uint8_t *rgb = malloc((size_t)w * h * 3);
        if (rgb) {
            for (int fy = 0; fy < h; fy++) {
                const uint8_t *o = (const uint8_t *)mp.pData + (size_t)fy * mp.RowPitch;
                uint8_t *dst = rgb + (size_t)fy * w * 3;
                for (int fx = 0; fx < w; fx++, o += 4, dst += 3) {
                    dst[0] = o[2];
                    dst[1] = o[1];
                    dst[2] = o[0];
                }
            }
            im->w = w;
            im->h = h;
            im->rgb = rgb;
            r = 0;
        }
        ID3D11DeviceContext_Unmap(d.ctx, (ID3D11Resource *)lect, 0);
    }
    ID3D11Texture2D_Release(lect);
    return r;
}

/* x, y: físicos, en coordenadas del escritorio */
static int por_gdi(int x, int y, int w, int h, Imagen *im)
{
    HDC pant = GetDC(NULL), mem = CreateCompatibleDC(pant);
    BITMAPINFO bi = {.bmiHeader = {.biSize = sizeof bi.bmiHeader, .biWidth = w, .biHeight = -h, .biPlanes = 1,
                                   .biBitCount = 32, .biCompression = BI_RGB}};
    void *px = NULL;
    HBITMAP bmp = CreateDIBSection(pant, &bi, DIB_RGB_COLORS, &px, NULL, 0);
    int r = -1;
    if (bmp) {
        HGDIOBJ viejo = SelectObject(mem, bmp);
        if (BitBlt(mem, 0, 0, w, h, pant, x, y, SRCCOPY)) {
            GdiFlush();
            uint8_t *rgb = malloc((size_t)w * h * 3);
            if (rgb) {
                const uint8_t *o = px;
                for (size_t i = 0; i < (size_t)w * h; i++, o += 4) {
                    rgb[i * 3] = o[2];
                    rgb[i * 3 + 1] = o[1];
                    rgb[i * 3 + 2] = o[0];
                }
                im->w = w;
                im->h = h;
                im->rgb = rgb;
                r = 0;
            }
        }
        SelectObject(mem, viejo);
        DeleteObject(bmp);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, pant);
    return r;
}

int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im)
{
    /* de lógico relativo al monitor a físico (el origen del monitor ya es físico: ver plat.c) */
    int px = (int)(x * m->escala + 0.5), py = (int)(y * m->escala + 0.5);
    int pw = (int)(w * m->escala + 0.5), ph = (int)(h * m->escala + 0.5);
    if (w <= 0) {
        px = py = 0;
        pw = m->w;
        ph = m->h;
    }
    if (px < 0) pw += px, px = 0;
    if (py < 0) ph += py, py = 0;
    if (px + pw > m->w) pw = m->w - px;
    if (py + ph > m->h) ph = m->h - py;
    if (pw <= 0 || ph <= 0) return -1;
    if (!por_dxgi(m, px, py, pw, ph, im)) return 0;
    if (!por_gdi(m->x + px, m->y + py, pw, ph, im)) return 0;
    fprintf(stderr, "GDI no pudo capturar %dx%d en %d,%d de %s (%dx%d): error %lu\n", pw, ph, m->x + px, m->y + py,
            m->nombre, m->w, m->h, GetLastError());
    return -1;
}

/* Sin cruda que guardar: el monitor entero se convierte de una (DXGI ya lo da en memoria) y se
 * recorta la zona. capturar_entera devuelve esa misma imagen. */
static Imagen entera;
static int hay_entera;

int capturar_diferida(const Monitor *m, int x, int y, int w, int h, Imagen *zona)
{
    hay_entera = 0;
    if (capturar(m, 0, 0, 0, 0, &entera)) return -1;
    if (x + w > entera.w) w = entera.w - x;
    if (y + h > entera.h) h = entera.h - y;
    if (x < 0 || y < 0 || w <= 0 || h <= 0) return -1;
    if (!zona->rgb || zona->w != w || zona->h != h) {
        uint8_t *b = malloc((size_t)w * (size_t)h * 3);
        if (!b) return -1;
        free(zona->rgb);
        zona->rgb = b;
        zona->w = w;
        zona->h = h;
    }
    for (int f = 0; f < h; f++)
        memcpy(zona->rgb + (size_t)f * (size_t)w * 3, entera.rgb + ((size_t)(y + f) * (size_t)entera.w + (size_t)x) * 3,
               (size_t)w * 3);
    hay_entera = 1;
    return 0;
}

int capturar_entera(Imagen *im)
{
    if (!hay_entera) return -1;
    if (!im->rgb || im->w != entera.w || im->h != entera.h) {
        uint8_t *b = malloc((size_t)entera.w * (size_t)entera.h * 3);
        if (!b) return -1;
        free(im->rgb);
        im->rgb = b;
        im->w = entera.w;
        im->h = entera.h;
    }
    memcpy(im->rgb, entera.rgb, (size_t)entera.w * (size_t)entera.h * 3);
    return 0;
}

void capturar_liberar(void)
{
    imagen_liberar(&entera);
    hay_entera = 0;
}

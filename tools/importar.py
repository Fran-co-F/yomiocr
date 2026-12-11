#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Convierte uno o más diccionarios Yomitan (.zip) en un índice binario que yomipop
mapea en memoria (mmap) y busca con búsqueda binaria: no hay parseo al arrancar.

Uso: importar.py salida.ydx dic1.zip [dic2.zip ...]
Al terminar escribe en stdout "TITULO\t<título del diccionario>" (lo usa la configuración).
Los diccionarios de frecuencias (term_meta_bank con "freq", como JPDB) dan un índice "YDF1" con el
mismo formato: cada entrada es una frecuencia (glosa = el texto a mostrar, puntaje = el valor).

Formato (little endian, todo u32):
  cabecera: magic "YDX1", n_claves, n_entradas, off_claves, off_refs, off_entradas, off_strings
  claves:   n_claves × {str, ref_inicio, ref_cant}   ordenadas por bytes UTF-8 de la clave
  refs:     u32 índices de entrada
  entradas: n_entradas × {termino, lectura, reglas, glosa, puntaje(i32), dic}
  strings:  UTF-8 terminados en NUL; los campos de arriba son offsets dentro de este bloque
La glosa es texto plano: una línea por acepción, "① (n,vs) def; def; def".
"""
import json
import os
import re
import shutil
import struct
import sys
import zipfile
from collections import defaultdict

CIRCULOS = "①②③④⑤⑥⑦⑧⑨⑩⑪⑫⑬⑭⑮⑯⑰⑱⑲⑳"
# Bloques de Jitendex que no van al popup.
SALTEAR = {"forms", "example-sentence-a", "example-sentence-b", "xref", "xref-glossary",
           "attribution", "attribution-footnote", "redirect-glossary"}
# Códigos que sirven para filtrar la deconjugación (familias verbales/adjetivales).
RE_REGLA = re.compile(r"^(v[15].*|vk|vs.*|vz|adj-i|adj-ix)$")


# Imágenes: en la glosa van como "\x01ruta|ancho|alto|unidad\x02" (unidad "em" o "px"; ancho y alto
# pueden faltar) y el archivo se extrae a la carpeta <salida>.img/. Solo PNG y JPEG (SVG no: los de
# Jitendex son etiquetas que ya salen como texto).
IMAGENES = set()
RE_IMG_OK = re.compile(r"\.(png|jpe?g)$", re.I)


def marca_imagen(n):
    ruta = str(n.get("path") or "").replace("\\", "/")
    partes = ruta.split("/")
    if (not RE_IMG_OK.search(ruta) or ruta.startswith("/") or ".." in partes
            or any(c in ruta for c in "|\x01\x02\r\n")):
        return ""
    IMAGENES.add(ruta)
    num = lambda v: f"{float(v):g}" if isinstance(v, (int, float)) and v > 0 else ""
    unidad = "em" if n.get("sizeUnits") == "em" else "px"
    return f"\x01{ruta}|{num(n.get('width'))}|{num(n.get('height'))}|{unidad}\x02"


def texto(n):
    """Texto plano de un nodo de contenido estructurado (sin furigana; imágenes como marcas)."""
    if n is None:
        return ""
    if isinstance(n, str):
        return n.replace("\x01", "").replace("\x02", "")
    if isinstance(n, list):
        return "".join(texto(x) for x in n)
    if isinstance(n, dict):
        if n.get("tag") == "img" or n.get("type") == "image":
            return marca_imagen(n)
        if n.get("tag") in ("rt", "rp"):
            return ""
        t = texto(n.get("content"))
        # bloques: salto de línea (los glosarios de Jitendex lo vuelven a juntar en una sola línea)
        return t + "\n" if n.get("tag") in ("div", "li", "tr", "br", "p", "ol", "ul", "table", "details") else t
    return ""


def acepciones(defs):
    """Devuelve (lineas, codigos) a partir del campo de definiciones de Yomitan."""
    lineas, codigos, pendientes, notas = [], [], [], []

    def visitar(n):
        if isinstance(n, list):
            for x in n:
                visitar(x)
            return
        if not isinstance(n, dict):
            return
        data = n.get("data") or {}
        tipo = data.get("content")
        if tipo in SALTEAR:
            return
        if data.get("code"):
            pendientes.append(data["code"])
            codigos.append(data["code"])
        if tipo == "glossary":
            c = n.get("content")
            items = c if isinstance(c, list) else [c]
            glosas = [re.sub(r"\s+", " ", texto(i)).strip() for i in items]  # una acepción, una línea
            glosas = [g for g in glosas if g]
            if glosas:
                lineas.append((list(pendientes), "; ".join(glosas)))
                pendientes.clear()
            return
        if tipo in ("sense-note", "info-gloss", "lang-source"):
            t = re.sub(r"\s+", " ", texto(n)).strip()  # nota: una línea
            if t and lineas:
                notas.append((len(lineas) - 1, t))
            return
        visitar(n.get("content"))

    def renglones(t):
        """Texto libre (monolingües): un renglón por línea, sin espacios en los bordes ni vacíos."""
        return "\n".join(r for r in (re.sub(r"[ \t]+", " ", x).strip() for x in t.split("\n")) if r)

    for d in defs:
        if isinstance(d, str):
            if renglones(d):
                lineas.append(([], renglones(d)))
        elif isinstance(d, dict):
            if d.get("type") == "text" and renglones(d.get("text") or ""):
                lineas.append(([], renglones(d["text"])))
            elif d.get("type") == "image" and marca_imagen(d):
                lineas.append(([], marca_imagen(d)))
            elif d.get("type") == "structured-content":
                antes = len(lineas)
                visitar(d.get("content"))
                if len(lineas) == antes:  # diccionario sin marcas de "glossary"
                    t = renglones(texto(d.get("content")))
                    if t:
                        lineas.append(([], t))

    salida = []
    for i, (cods, g) in enumerate(lineas):
        num = CIRCULOS[i] if len(lineas) > 1 and i < len(CIRCULOS) else ("·" if len(lineas) > 1 else "")
        pre = "(" + ",".join(cods) + ") " if cods else ""
        # el número va en el primer renglón; los demás (texto libre de varios renglones) van tal cual
        salida.append((num + " " if num else "") + pre + g)
        for (j, t) in notas:
            if j == i:
                salida.append("   ※ " + t)
    return salida, codigos


def tiene_kanji(s):
    return any(0x3400 <= ord(c) <= 0x9FFF or 0xF900 <= ord(c) <= 0xFAFF for c in s)


def frecuencia(dato):
    """(lectura, valor, texto) de una fila "freq" de term_meta_bank (los varios formatos de Yomitan)."""
    lectura = None
    if isinstance(dato, dict) and "frequency" in dato:
        lectura, dato = dato.get("reading"), dato["frequency"]
    if isinstance(dato, dict):
        valor = dato.get("value")
        texto_ = dato.get("displayValue")
    else:
        valor, texto_ = dato, None
    try:
        valor = int(valor)
    except (TypeError, ValueError):
        m = re.match(r"\d+", str(valor or texto_ or ""))
        valor = int(m.group(0)) if m else 0
    return lectura or "", valor, str(texto_ if texto_ is not None else valor)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    salida, zips = sys.argv[1], sys.argv[2:]
    entradas = []                 # (termino, lectura, reglas, glosa, puntaje, dic)
    claves = defaultdict(list)    # superficie -> [índices de entrada]

    titulos = []
    tipo = None  # "palabras" o "frecuencias": no se mezclan en un mismo índice
    for ndic, ruta in enumerate(zips):
        try:
            zf = zipfile.ZipFile(ruta)
        except (OSError, zipfile.BadZipFile) as e:
            sys.exit(f"{ruta.rsplit('/', 1)[-1]}: no se puede abrir como .zip ({e})")
        with zf:
            nombres = sorted((n for n in zf.namelist() if re.search(r"(^|/)term_bank_\d+\.json$", n)),
                             key=lambda n: int(re.search(r"(\d+)\.json$", n).group(1)))
            metas = sorted(n for n in zf.namelist() if re.search(r"(^|/)term_meta_bank_\d+\.json$", n))
            freqs = []  # (término, lectura, valor, texto)
            if not nombres:
                for nom in metas:
                    for fila in json.load(zf.open(nom)):
                        if len(fila) >= 3 and fila[1] == "freq":
                            freqs.append((fila[0],) + frecuencia(fila[2]))
                if not freqs:
                    sys.exit(f"{ruta.rsplit('/', 1)[-1]}: no es un diccionario de palabras ni de frecuencias de "
                             "Yomitan (los de kanji o de acento no sirven)")
            este = "frecuencias" if freqs else "palabras"
            if tipo and tipo != este:
                sys.exit("no se pueden juntar diccionarios de palabras y de frecuencias en un mismo índice")
            tipo = este
            titulo = None
            indices = [n for n in zf.namelist() if re.search(r"(^|/)index\.json$", n)]
            try:  # puede estar en una subcarpeta, como los term_bank
                titulo = json.load(zf.open(min(indices, key=len))).get("title") if indices else None
            except (KeyError, ValueError, AttributeError):
                pass
            titulos.append(str(titulo).strip() if titulo else re.sub(r"\.zip$", "", ruta.rsplit("/", 1)[-1]))
            # las rutas de las imágenes son relativas a donde está index.json
            raiz = min(indices, key=len).rsplit("/", 1)[0] + "/" if indices and "/" in min(indices, key=len) else ""
            IMAGENES.clear()
            for (termino, lectura, valor, texto_) in freqs:
                idx = len(entradas)
                entradas.append((termino, lectura if lectura != termino else "", "", texto_, valor, ndic))
                claves[termino].append(idx)
            grupos = defaultdict(list)
            sueltas = 0
            for nom in nombres:
                for fila in json.load(zf.open(nom)):
                    seq = fila[6] if len(fila) > 6 and fila[6] else None
                    if seq is None:
                        sueltas += 1
                        seq = ("s", sueltas)
                    grupos[seq].append(fila)
            for filas in grupos.values():
                lineas, reglas, puntaje = [], set(), None
                for f in filas:
                    l, cods = acepciones(f[5])
                    for x in l:
                        if x not in lineas:
                            lineas.append(x)
                    reglas.update(r for r in (f[3] or "").split() if r)
                    reglas.update(c for c in cods if RE_REGLA.match(c))
                    puntaje = f[4] if puntaje is None else max(puntaje, f[4])
                if not lineas or all(x.startswith("⟶") for x in lineas):
                    continue  # vacía o solo redirección a otra entrada
                termino, lectura = filas[0][0], filas[0][1] or ""
                idx = len(entradas)
                entradas.append((termino, lectura if lectura != termino else "", " ".join(sorted(reglas)),
                                 "\n".join(lineas), int(puntaje or 0), ndic))
                vistas = set()
                for f in filas:
                    for s in (f[0], f[1]):
                        if s and s not in vistas:
                            vistas.add(s)
                            claves[s].append(idx)
            if IMAGENES:
                carpeta = re.sub(r"\.ydx$", "", salida) + ".img"
                if ndic == 0 and os.path.isdir(carpeta):
                    shutil.rmtree(carpeta)  # de una importación anterior a la misma salida
                nimg = 0
                for r in sorted(IMAGENES):
                    try:
                        datos = zf.read(raiz + r)
                    except KeyError:
                        continue  # la glosa la nombra pero el .zip no la trae: el popup la saltea
                    destino = os.path.join(carpeta, r)
                    os.makedirs(os.path.dirname(destino), exist_ok=True)
                    with open(destino, "wb") as fi:
                        fi.write(datos)
                    nimg += 1
                print(f"{ruta}: {nimg} imágenes en {carpeta}", file=sys.stderr)
        print(f"{ruta}: {len(entradas)} entradas, {len(claves)} claves", file=sys.stderr)

    strings = bytearray(b"\0")
    cache = {"": 0}

    def s(x):
        if x not in cache:
            cache[x] = len(strings)
            strings.extend(x.encode() + b"\0")
        return cache[x]

    orden = sorted(claves, key=lambda k: k.encode())
    tabla_claves, refs = bytearray(), bytearray()
    nref = 0
    for k in orden:
        ids = sorted(set(claves[k]), key=lambda i: -entradas[i][4])
        tabla_claves += struct.pack("<III", s(k), nref, len(ids))
        refs += struct.pack(f"<{len(ids)}I", *ids)
        nref += len(ids)
    tabla_entradas = bytearray()
    for (t, l, r, g, p, d) in entradas:
        tabla_entradas += struct.pack("<IIIIiI", s(t), s(l), s(r), s(g), p, d)

    cab = 4 + 6 * 4
    off_claves = cab
    off_refs = off_claves + len(tabla_claves)
    off_entradas = off_refs + len(refs)
    off_strings = off_entradas + len(tabla_entradas)
    with open(salida, "wb") as f:
        # YDF1: mismo formato, pero cada entrada es una frecuencia (glosa = lo que se muestra, puntaje = valor)
        f.write((b"YDF1" if tipo == "frecuencias" else b"YDX1") + struct.pack("<6I", len(orden), len(entradas), off_claves, off_refs,
                                      off_entradas, off_strings))
        f.write(tabla_claves)
        f.write(refs)
        f.write(tabla_entradas)
        f.write(strings)
    print(f"{salida}: {len(orden)} claves, {len(entradas)} entradas, "
          f"{(off_strings + len(strings)) / 1e6:.1f} MB", file=sys.stderr)
    # para yomiocr -c: el nombre que se muestra en la lista y en el popup
    print("TITULO\t" + re.sub(r"[\t\r\n]", " ", " + ".join(titulos)), flush=True)


if __name__ == "__main__":
    main()

"""pnglite.py — 纯标准库 PNG 读写（8bit RGB/RGBA），报告生成器做缩略图/裁剪用。"""
import struct, zlib

def read_png(path):
    d = open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError('not png: ' + path)
    pos = 8; idat = bytearray(); w = h = bd = ct = None
    while pos < len(d):
        ln = struct.unpack('>I', d[pos:pos + 4])[0]
        typ = d[pos + 4:pos + 8]
        data = d[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if typ == b'IHDR':
            w, h, bd, ct, _, _, il = struct.unpack('>IIBBBBB', data)
            if bd != 8 or il != 0:
                raise ValueError('unsupported png %s bit=%d interlace=%d' % (path, bd, il))
            if ct not in (0, 2, 4, 6):
                raise ValueError('unsupported png color type %d' % ct)
        elif typ == b'IDAT':
            idat += data
        elif typ == b'IEND':
            break
    raw = zlib.decompress(bytes(idat))
    ch = {0: 1, 2: 3, 4: 2, 6: 4}[ct]
    stride = w * ch
    out = bytearray(h * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]; p += 1
        line = bytearray(raw[p:p + stride]); p += stride
        if f == 1:
            for i in range(ch, stride):
                line[i] = (line[i] + line[i - ch]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - ch] if i >= ch else 0
                b = prev[i]
                c = prev[i - ch] if i >= ch else 0
                pa = abs(b - c); pb = abs(a - c); pc = abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, ch, bytes(out)

def write_png(path, w, h, rgb):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    def chunk(t, data):
        return struct.pack('>I', len(data)) + t + data + struct.pack('>I', zlib.crc32(t + data) & 0xffffffff)
    ihdr = struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
                           chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))

def crop_scale(src, dst, x0, y0, cw, chh, scale=1):
    w, h, ch, px = read_png(src)
    x1 = min(w, x0 + cw); y1 = min(h, y0 + chh)
    ow = (x1 - x0) * scale; oh = (y1 - y0) * scale
    o = bytearray(ow * oh * 3)
    for y in range(y0, y1):
        row = []
        for x in range(x0, x1):
            i = (y * w + x) * ch
            r, g, b = px[i], px[i + 1], px[i + 2]
            row.extend([r, g, b] * scale)
        rs = bytes(row)
        for dy in range(scale):
            j = ((y - y0) * scale + dy) * ow * 3
            o[j:j + ow * 3] = rs
    write_png(dst, ow, oh, bytes(o))

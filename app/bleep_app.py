#!/usr/bin/env python3
"""App local del BLEEP DRUM: sirve el simulador y graba la placa por ISP con avrdude.

Solo usa la biblioteca estandar. Escucha unicamente en 127.0.0.1.
"""
import datetime
import glob
import json
import os
import re
import secrets
import shutil
import subprocess
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.abspath(__file__))
FW_DIR = os.path.join(ROOT, 'firmwares')
BACKUP_DIR = os.path.join(ROOT, 'backups')
TOKEN = secrets.token_hex(16)
DRYRUN = os.environ.get('BLEEP_DRYRUN') == '1'     # solo para pruebas: programador simulado
FLASH_SIZE = 32768
MAX_PHRASES = 16
PHRASE_AREA = 1016          # bytes de EEPROM para frases (BLEEP TALK guarda sus ajustes despues)

PROGRAMMERS = {'atmelice': 'atmelice_isp', 'avrisp2': 'avrisp2'}
if DRYRUN:
    PROGRAMMERS['dryrun'] = 'dryrun'
PARTS = {'m328p', 'm328'}
# 16 MHz con resonador externo, sin bootloader, BOD a 2,7 V
SAFE_FUSES = {'lfuse': 0xFF, 'hfuse': 0xD9, 'efuse': 0xFD}
FUSE_MASK = {'lfuse': 0xFF, 'hfuse': 0xFF, 'efuse': 0x07}  # efuse solo usa 3 bits

avr_lock = threading.Lock()


def find_avrdude():
    """Devuelve (ejecutable, conf, version) o (None, None, None)."""
    candidates = []
    if os.environ.get('AVRDUDE'):
        candidates.append((os.environ['AVRDUDE'], os.environ.get('AVRDUDE_CONF')))
    base = os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Arduino15', 'packages', 'arduino', 'tools', 'avrdude')
    found = glob.glob(os.path.join(base, '*', 'bin', 'avrdude.exe'))

    def version_key(path):
        return [int(n) for n in re.findall(r'\d+', os.path.basename(os.path.dirname(os.path.dirname(path))))]

    for exe in sorted(found, key=version_key, reverse=True):
        candidates.append((exe, os.path.join(os.path.dirname(os.path.dirname(exe)), 'etc', 'avrdude.conf')))
    if shutil.which('avrdude'):
        candidates.append((shutil.which('avrdude'), None))

    for exe, conf in candidates:
        try:
            out = subprocess.run([exe, '-?'], capture_output=True, text=True, timeout=15)
        except (OSError, subprocess.SubprocessError):
            continue
        m = re.search(r'version\s+(\d+)\.(\d+)', out.stdout + out.stderr)
        if m and (int(m.group(1)), int(m.group(2))) >= (6, 4):   # versiones viejas no conocen Atmel-ICE
            return exe, conf if conf and os.path.isfile(conf) else None, m.group(1) + '.' + m.group(2)
    return None, None, None


AVRDUDE, AVRDUDE_CONF, AVRDUDE_VERSION = find_avrdude()


class UserError(Exception):
    pass


def parse_hex(text):
    """Valida un Intel HEX y devuelve el numero de bytes y la direccion final."""
    upper = 0
    count = 0
    top = 0
    ended = False
    for number, line in enumerate(text.split('\n'), 1):
        line = line.strip()
        if not line:
            continue
        if ended:
            raise UserError('Hay datos despues del registro final (linea %d).' % number)
        if not re.fullmatch(r':([0-9A-Fa-f]{2}){5,}', line):
            raise UserError('La linea %d no es Intel HEX.' % number)
        raw = bytes.fromhex(line[1:])
        if len(raw) != raw[0] + 5:
            raise UserError('Longitud incorrecta en la linea %d.' % number)
        if sum(raw) & 0xFF:
            raise UserError('Checksum incorrecto en la linea %d.' % number)
        kind = raw[3]
        if kind == 0:
            end = upper + (raw[1] << 8 | raw[2]) + raw[0]
            count += raw[0]
            top = max(top, end)
        elif kind == 1:
            ended = True
        elif kind in (2, 4):
            upper = (raw[4] << 8 | raw[5]) << (4 if kind == 2 else 16)
        elif kind not in (3, 5):
            raise UserError('Tipo de registro desconocido en la linea %d.' % number)
    if not ended or not count:
        raise UserError('El HEX esta incompleto o vacio.')
    if top > FLASH_SIZE:
        raise UserError('No cabe: llega a la direccion %d y la flash tiene %d bytes.' % (top, FLASH_SIZE))
    return count, top


def build_phrases(phrases):
    """Convierte las frases (listas de codigos SpeakJet) en la imagen de EEPROM de BLEEP TALK."""
    if not isinstance(phrases, list) or not 1 <= len(phrases) <= MAX_PHRASES:
        raise UserError('Tiene que haber entre 1 y %d frases.' % MAX_PHRASES)
    data = []
    for number, codes in enumerate(phrases, 1):
        if (not isinstance(codes, list) or not 0 < len(codes) < PHRASE_AREA
                or not all(type(c) is int and 0 <= c <= 255 for c in codes)):
            raise UserError('La frase %d no es valida.' % number)
        i = 0
        while i < len(codes):
            if codes[i] == 255:
                raise UserError('La frase %d contiene un fin de frase antes de tiempo.' % number)
            if 20 <= codes[i] <= 30 and codes[i] != 27:      # comandos con un octeto de argumento
                i += 1
                if i >= len(codes):
                    raise UserError('A la frase %d le falta el valor de un comando.' % number)
            i += 1
        data += codes + [255]
    if len(data) > PHRASE_AREA - 8:
        raise UserError('Las frases ocupan %d bytes y caben %d.' % (len(data), PHRASE_AREA - 8))
    return [ord('S'), ord('J'), 1, len(phrases), len(data) & 255, len(data) >> 8, sum(data) & 255, 0] + data


def to_intel_hex(values):
    lines = []
    for address in range(0, len(values), 16):
        chunk = values[address:address + 16]
        record = [len(chunk), address >> 8, address & 255, 0] + chunk
        record.append(-sum(record) & 255)
        lines.append(':' + ''.join('%02X' % b for b in record))
    return '\n'.join(lines + [':00000001FF']) + '\n'


def work_folder(firmware_id, image=None):
    """Carpeta temporal con el firmware y, si hay, la imagen de frases: avrdude usa nombres relativos."""
    folder = os.path.join(BACKUP_DIR, '.tmp', 'grabar')
    os.makedirs(folder, exist_ok=True)
    shutil.copyfile(os.path.join(FW_DIR, firmware_id, 'firmware.hex'), os.path.join(folder, 'firmware.hex'))
    if image is not None:
        with open(os.path.join(folder, 'frases.hex'), 'w', encoding='ascii', newline='\n') as f:
            f.write(to_intel_hex(image))
    return folder


def list_firmwares():
    items = []
    for info_path in sorted(glob.glob(os.path.join(FW_DIR, '*', 'info.json'))):
        folder = os.path.dirname(info_path)
        try:
            with open(info_path, encoding='utf-8') as f:
                info = json.load(f)
            with open(os.path.join(folder, 'firmware.hex'), encoding='ascii') as f:
                size, _ = parse_hex(f.read())
        except (OSError, ValueError, UserError) as err:
            print('Firmware ignorado en %s: %s' % (folder, err))
            continue
        items.append({'id': os.path.basename(folder), 'name': str(info.get('name', os.path.basename(folder))),
                      'description': str(info.get('description', '')), 'engine': info.get('engine'),
                      'order': info.get('order', 100), 'size': size, 'phrases': info.get('phrases') is True})
    return sorted(items, key=lambda x: (x['order'], x['name']))


def add_firmware(data):
    name = str(data.get('name', '')).strip()[:60]
    text = str(data.get('hex', ''))
    if not name:
        raise UserError('Pon un nombre al firmware.')
    parse_hex(text)
    slug = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-') or 'firmware'
    folder = os.path.join(FW_DIR, slug)
    n = 2
    while os.path.exists(folder):
        folder = os.path.join(FW_DIR, '%s-%d' % (slug, n))
        n += 1
    os.makedirs(folder)
    with open(os.path.join(folder, 'firmware.hex'), 'w', encoding='ascii', newline='\n') as f:
        f.write(text.replace('\r', ''))
    with open(os.path.join(folder, 'info.json'), 'w', encoding='utf-8') as f:
        json.dump({'name': name, 'description': str(data.get('description', '')).strip()[:300], 'engine': None}, f,
                  ensure_ascii=False, indent=2)
    return os.path.basename(folder)


def target(data):
    """Argumentos comunes de avrdude a partir de la peticion (solo valores de listas cerradas)."""
    if not AVRDUDE:
        raise UserError('No encuentro avrdude 6.4 o posterior. Instala el nucleo AVR de Arduino.')
    programmer = PROGRAMMERS.get(data.get('programmer'))
    part = data.get('part')
    if not programmer or part not in PARTS:
        raise UserError('Programador o chip no valido.')
    args = [AVRDUDE]
    if AVRDUDE_CONF:
        args += ['-C', AVRDUDE_CONF]
    args += ['-c', programmer, '-p', part]
    if programmer != 'dryrun':
        args += ['-P', 'usb']
        if data.get('slow', True):
            args += ['-B', '8']      # 125 kHz: sirve tambien para chips nuevos a 1 MHz
    return args


def run(args, steps, title, cwd=ROOT):
    try:
        p = subprocess.run(args, cwd=cwd, capture_output=True, text=True, errors='replace', timeout=180)
        rc, out, err = p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        rc, out, err = -1, '', 'avrdude no respondio en 180 s.'
    except OSError as e:
        rc, out, err = -1, '', str(e)
    shown = ' '.join('"%s"' % a if ' ' in a else a for a in ['avrdude'] + args[1:])
    steps.append({'title': title, 'command': shown, 'code': rc, 'output': (err + out).strip()})
    return rc == 0, out


def read_fuses(base, steps):
    """Lee los fusibles (no escribe nada)."""
    names = ['lfuse', 'hfuse', 'efuse']
    folder = os.path.join(BACKUP_DIR, '.tmp')
    os.makedirs(folder, exist_ok=True)
    args = list(base)
    for n in names:
        if os.path.exists(os.path.join(folder, n)):
            os.remove(os.path.join(folder, n))
        args += ['-U', '%s:r:%s:h' % (n, n)]
    ok, _ = run(args, steps, 'Leer firma y fusibles', cwd=folder)
    fuses = {}
    if ok:
        for n in names:
            try:
                with open(os.path.join(folder, n)) as f:
                    fuses[n] = int(f.read().strip().split(',')[0], 0)
            except (OSError, ValueError):
                pass
    return ok, fuses


def fuse_warning(fuses):
    if len(fuses) < 3:
        return None
    wrong = ['%s=0x%02X (esperado 0x%02X)' % (k, fuses[k], v) for k, v in SAFE_FUSES.items()
             if (fuses[k] ^ v) & FUSE_MASK[k]]
    if not wrong:
        return None
    text = 'Fusibles distintos de los recomendados: ' + ', '.join(wrong) + '.'
    if fuses['lfuse'] & 0x0F < 0x08 or not fuses['lfuse'] & 0x80:
        text += ' Con este lfuse el chip no va a 16 MHz y el firmware sonara lento.'
    return text


def api_detect(data):
    steps = []
    ok, fuses = read_fuses(target(data), steps)
    return {'ok': ok, 'steps': steps, 'fuses': fuses, 'warning': fuse_warning(fuses)}


def api_flash(data):
    base = target(data)
    fw = next((f for f in list_firmwares() if f['id'] == data.get('firmware')), None)
    if not fw:
        raise UserError('Ese firmware no existe.')
    # las frases se validan antes de tocar el chip
    image = build_phrases(data['phrases']) if fw['phrases'] and data.get('phrases') is not None else None
    steps = []
    result = {'ok': False, 'steps': steps}

    if data.get('backup', True):
        stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f')[:-3]
        folder = os.path.join(BACKUP_DIR, stamp)
        os.makedirs(folder)
        args = base + ['-U', 'flash:r:flash.hex:i', '-U', 'eeprom:r:eeprom.hex:i', '-U', 'lfuse:r:lfuse.txt:h',
                       '-U', 'hfuse:r:hfuse.txt:h', '-U', 'efuse:r:efuse.txt:h']
        ok, _ = run(args, steps, 'Copia de seguridad del chip', cwd=folder)
        if not ok:
            result['message'] = 'La copia de seguridad fallo, asi que no se ha grabado nada.'
            return result
        result['backup'] = os.path.relpath(folder, ROOT)

    # avrdude borra el chip, graba la flash y la verifica; las frases van despues, a la EEPROM
    args = base + ['-U', 'flash:w:firmware.hex:i']
    if image is not None:
        args += ['-U', 'eeprom:w:frases.hex:i']
    ok, _ = run(args, steps, 'Grabar y verificar ' + fw['name'], cwd=work_folder(fw['id'], image))
    result['ok'] = ok
    done = 'Grabado y verificado: ' + fw['name']
    if image is not None:
        done += ' con %d frases' % image[3]
    result['message'] = done if ok else \
        'La grabacion fallo. El chip puede haber quedado borrado: vuelve a grabar antes de usarlo.'
    if ok:
        _, fuses = read_fuses(base, steps)
        result['fuses'] = fuses
        result['warning'] = fuse_warning(fuses)
    return result


def api_phrases(data):
    """Cambia solo las frases, comprobando antes que el chip tiene BLEEP TALK."""
    base = target(data)
    fw = next((f for f in list_firmwares() if f['id'] == data.get('firmware') and f['phrases']), None)
    if not fw:
        raise UserError('Ese firmware no admite frases.')
    image = build_phrases(data.get('phrases'))
    folder = work_folder(fw['id'], image)
    steps = []
    ok, _ = run(base + ['-U', 'flash:v:firmware.hex:i'], steps, 'Comprobar que el chip tiene ' + fw['name'], cwd=folder)
    if not ok:
        return {'ok': False, 'steps': steps, 'message': 'No se ha escrito nada: el chip no tiene esta version de '
                'BLEEP TALK o no se puede leer. Graba primero el firmware completo.'}
    result = {'ok': False, 'steps': steps}
    if data.get('backup', True):
        stamp = datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f')[:-3]
        backup = os.path.join(BACKUP_DIR, stamp)
        os.makedirs(backup)
        ok, _ = run(base + ['-U', 'eeprom:r:eeprom.hex:i'], steps, 'Copia de la EEPROM', cwd=backup)
        if not ok:
            result['message'] = 'La copia de seguridad fallo, asi que no se ha escrito nada.'
            return result
        result['backup'] = os.path.relpath(backup, ROOT)
    ok, _ = run(base + ['-U', 'eeprom:w:frases.hex:i'], steps, 'Grabar y verificar las frases', cwd=folder)
    result['ok'] = ok
    result['message'] = '%d frases grabadas y verificadas (%d bytes).' % (image[3], len(image)) if ok else \
        'No se pudieron grabar las frases. Vuelve a intentarlo.'
    return result


def api_fuses(data):
    base = target(data)
    if data.get('confirm') is not True or data.get('resonator') is not True:
        raise UserError('Falta confirmar que el resonador de 16 MHz esta montado.')
    steps = []
    ok, before = read_fuses(base, steps)     # si no se puede leer, no se escribe
    if not ok:
        return {'ok': False, 'steps': steps, 'message': 'No se pudo leer el chip. No se ha escrito nada.'}
    args = list(base)
    for name, value in SAFE_FUSES.items():
        args += ['-U', '%s:w:0x%02X:m' % (name, value)]
    ok, _ = run(args, steps, 'Escribir fusibles')
    _, after = read_fuses(base, steps)
    ok = ok and len(after) == 3 and not fuse_warning(after)   # solo es correcto si la relectura coincide
    return {'ok': ok, 'steps': steps, 'fuses': after, 'warning': fuse_warning(after),
            'message': 'Fusibles escritos y comprobados.' if ok else 'No se pudo confirmar la escritura de los fusibles.',
            'before': before}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def host_ok(self):
        # evita que otra web llegue aqui mediante DNS rebinding
        port = self.server.server_address[1]
        return self.headers.get('Host') in ('127.0.0.1:%d' % port, 'localhost:%d' % port)

    def send(self, code, body, ctype='application/json; charset=utf-8'):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode('utf-8')
        self.send_response(code)
        self.send_header('Content-Type', ctype)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('X-Frame-Options', 'DENY')
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if not self.host_ok():
            return self.send(403, {'error': 'host no permitido'})
        if self.path in ('/', '/index.html'):
            with open(os.path.join(ROOT, 'index.html'), 'rb') as f:
                return self.send(200, b'<!doctype html>\n' + f.read(), 'text/html; charset=utf-8')
        if self.path == '/api/status':
            return self.send(200, {'app': 'bleep-drum', 'token': TOKEN, 'avrdude': AVRDUDE_VERSION, 'dryrun': DRYRUN})
        if self.path == '/api/firmwares':
            return self.send(200, {'firmwares': list_firmwares()})
        self.send(404, {'error': 'no existe'})

    def do_POST(self):
        origin = self.headers.get('Origin')
        port = self.server.server_address[1]
        if (not self.host_ok() or not secrets.compare_digest(self.headers.get('X-Bleep-Token', ''), TOKEN)
                or origin not in (None, 'http://127.0.0.1:%d' % port, 'http://localhost:%d' % port)):
            return self.send(403, {'error': 'peticion no autorizada'})
        try:
            length = int(self.headers.get('Content-Length', 0))
            if not 0 < length <= 400000:
                raise UserError('Peticion demasiado grande o vacia.')
            data = json.loads(self.rfile.read(length).decode('utf-8'))
            if not isinstance(data, dict):
                raise UserError('Peticion no valida.')
            if self.path == '/api/firmwares':
                return self.send(200, {'id': add_firmware(data)})
            action = {'/api/detect': api_detect, '/api/flash': api_flash, '/api/fuses': api_fuses,
                      '/api/phrases': api_phrases}.get(self.path)
            if not action:
                return self.send(404, {'error': 'no existe'})
            if not avr_lock.acquire(blocking=False):
                raise UserError('Ya hay una operacion con el programador en marcha.')
            try:
                return self.send(200, action(data))
            finally:
                avr_lock.release()
        except UserError as err:
            self.send(400, {'error': str(err)})
        except ValueError:
            self.send(400, {'error': 'Datos no validos.'})
        except OSError as err:
            self.send(500, {'error': str(err)})


def main():
    server = None
    first = int(os.environ.get('BLEEP_PORT', 8737))
    for port in range(first, first + 10):
        try:
            server = ThreadingHTTPServer(('127.0.0.1', port), Handler)
            break
        except OSError:
            continue
    if not server:
        sys.exit('No hay ningun puerto libre.')
    url = 'http://127.0.0.1:%d/' % server.server_address[1]
    print('BLEEP DRUM en ' + url)
    print('avrdude: ' + ('%s (%s)' % (AVRDUDE_VERSION, AVRDUDE) if AVRDUDE else 'NO ENCONTRADO'))
    print('Deja esta ventana abierta. Ctrl+C para cerrar.')
    if '--no-browser' not in sys.argv:
        threading.Timer(0.6, webbrowser.open, [url]).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()

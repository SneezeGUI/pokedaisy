"""Real SDL cheat menu, persistence and core wiring on original diagnostic ROMs only."""
from pathlib import Path
import os, shutil, subprocess, sys, tempfile, zlib

binary, cores, diagnostics = (Path(a).resolve() for a in sys.argv[1:4])
base = dict(os.environ, POCKET_CORE_DIR=str(cores), SDL_AUDIODRIVER='dummy', POCKET_WINDOW='512x384')
base.setdefault('SDL_VIDEODRIVER', 'dummy')
base.setdefault('SDL_RENDER_DRIVER', 'software')
for key in ('POCKET_KEYS', 'POCKET_TEXT', 'POCKET_TEXT_CANCEL', 'POCKET_RESUME', 'POCKET_PAD', 'POCKET_RAWKEY',
            'POCKET_MOUSE', 'POCKET_CLOSE'):
    base.pop(key, None)

def run(data, script=None, frames=30, rom=None, text=None, extra=None, expected=0):
    env = dict(base)
    if script is not None:
        env['POCKET_KEYS'] = script
    if text is not None:
        env['POCKET_TEXT'] = text
    if extra:
        env.update(extra)
    command = [str(binary), '--data', str(data), '--frames', str(frames)]
    if rom is not None:
        command.append(str(rom))
    try:
        result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=60)
    except subprocess.TimeoutExpired as error:
        raise AssertionError((command, 'timeout', error.stdout, error.stderr)) from error
    assert result.returncode == expected, (command, result.returncode, result.stderr[-5000:])
    return result.stderr

def settings(data):
    path = data / 'host.ini'
    if not path.exists():
        return {}
    return dict(line.split('=', 1) for line in path.read_text().splitlines() if '=' in line)

def store(data, rom):
    return data / 'cheats' / f'{zlib.crc32(rom.read_bytes()):08x}.cheats'

def fnv(data):
    value = 1469598103934665603
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value

def corrupt_committed_resume(state):
    state.write_bytes(bytes(state.stat().st_size))
    battery = state.with_suffix('.sav').read_bytes()
    state.with_suffix('.ready').write_text(
        f'PDR1 {fnv(state.read_bytes()):016x} {fnv(battery):016x}\n')

def open_game_cheats(start=10):
    # CHEATS immediately precedes QUIT, leaving every pre-existing host-menu row index unchanged.
    return f'{start}:menu,{start + 10}:up,{start + 20}:up,{start + 30}:a'

def add_multiline(start):
    # Root ADD, then CODE (NAME keeps its deterministic fallback, TYPE stays AUTO), then VALIDATE AND SAVE.
    return ','.join([f'{start}:down', f'{start + 10}:a', f'{start + 20}:down', f'{start + 30}:down',
                     f'{start + 40}:a', f'{start + 60}:down', f'{start + 70}:a'])

with tempfile.TemporaryDirectory(prefix='pd-cheat-menu-') as temporary:
    root = Path(temporary)

    data = root / 'gba'
    (data / 'roms').mkdir(parents=True)
    rom = data / 'roms/diagnostic.gba'
    shutil.copy(diagnostics / 'diagnostic.gba', rom)
    original = rom.read_bytes()
    cheat_store = store(data, rom)
    code = '\n'.join(f'002030{i * 4:02X} {i + 1:08X}' for i in range(6))
    assert len(code) > 64 and all(len(line) == 17 for line in code.splitlines())
    script = open_game_cheats() + ',' + add_multiline(100) + ',180:up,190:up,200:up,210:a'
    log = run(data, script, 240, rom, code)
    assert 'Cheats: text accepted' in log and 'engine compatibility unverified' in log, log
    assert 'Cheat master ON saved' in log and 'core reset, applied 1 enabled entries' in log, log
    assert settings(data)['cheats_enabled'] == '1' and settings(data)['auto_resume'] == '0'
    saved = cheat_store.read_text()
    assert saved.count('002030') == 6 and '!disabled' not in saved
    assert rom.read_bytes() == original

    log = run(data, frames=8, rom=rom, extra={'POCKET_RESUME': '1'})
    assert 'Resume state saved' in log and settings(data)['auto_resume'] == '0', log
    # Initial load and ordinary resume both install the retained list between frames.
    log = run(data, frames=8, rom=rom, extra={'POCKET_RESUME': '1'})
    assert 'Resumed from last session' in log, log
    assert log.count('core reset, applied 1 enabled entries') >= 2, log
    # A same-length corrupt state with a valid commit reaches deserialization, then core_restart reapplies the cheats.
    resume_state = data / 'states/diagnostic.gba.armgba.resume.ss'
    corrupt_committed_resume(resume_state)
    log = run(data, frames=8, rom=rom, extra={'POCKET_RESUME': '1'})
    assert 'Resume load failed; game restarted' in log, log
    assert log.count('core reset, applied 1 enabled entries') >= 2, log
    assert rom.read_bytes() == original

    # Master OFF clears the core without changing the per-cheat flag in the Android-compatible file.
    log = run(data, open_game_cheats() + ',100:a', 130, rom)
    assert 'Cheat master OFF saved; core codes cleared' in log and 'core reset, applied 0 enabled entries' in log, log
    assert settings(data)['cheats_enabled'] == '0' and '!disabled' not in cheat_store.read_text()

    # A live per-cheat toggle persists independently, then removal requires a second confirming action.
    script = open_game_cheats() + ',100:a,110:down,120:down,130:down,140:a'
    log = run(data, script, 170, rom)
    assert 'Cheat 1 OFF saved' in log and '!disabled' in cheat_store.read_text(), log
    assert settings(data)['cheats_enabled'] == '1'
    script = open_game_cheats() + ',100:down,110:down,120:down,130:x,140:a,150:x,160:down,170:a'
    log = run(data, script, 200, rom)
    assert 'Cheat removal saved; core codes refreshed' in log and not cheat_store.exists(), log

    # A bad later line rejects the whole typed entry and never creates a partial store.
    script = open_game_cheats() + ',' + add_multiline(100)
    log = run(data, script, 200, rom, '02003000 0000005A\nBAD')
    assert 'nothing added' in log and not cheat_store.exists(), log
    assert rom.read_bytes() == original

    # B opens the game's existing options; every cheat-page action and the launch back on GAMES is pointer-only.
    data = root / 'pointer'
    (data / 'roms').mkdir(parents=True)
    rom = data / 'roms/diagnostic.gba'
    shutil.copy(diagnostics / 'diagnostic.gba', rom)
    original = rom.read_bytes()
    cheat_store = store(data, rom)
    cheat_store.parent.mkdir(parents=True)
    cheat_store.write_text('# Pointer\n02000000 00000001\n')
    mouse = ','.join([
        '20:200:218:c',   # CHEATS in the game options
        '30:20:67:c',     # ADD CHEAT
        '40:20:121:c',    # CANCEL, back to the root list
        '50:20:121:c',    # REMOVE MODE
        '60:20:103:c',    # the stored cheat
        '70:20:49:c',     # CANCEL removal
        '80:20:103:c',    # the stored cheat again
        '90:20:67:c',     # REMOVE PERMANENTLY
        '100:20:121:c',   # BACK / CLOSE, now the empty root's last row
        '110:150:125:c',  # the game on GAMES; CLOSE must not remain open or consume this click
    ])
    keys = '10:b,120:menu,130:up,140:a,150:down,160:a'
    log = run(data, keys, 180, extra={'POCKET_MOUSE': mouse, 'POCKET_CLOSE': '170'})
    assert 'Cheat removal saved; core codes refreshed' in log and not cheat_store.exists(), log[-4000:]
    assert log.count('ROM CRC') >= 2, ('pointer CLOSE did not return to GAMES', log[-4000:])
    assert rom.read_bytes() == original

    # In-game CLOSE returns to the host menu, so one following B resumes and the next action reaches the running game.
    data = root / 'pointer-game'
    (data / 'roms').mkdir(parents=True)
    rom = data / 'roms/diagnostic.gba'
    shutil.copy(diagnostics / 'diagnostic.gba', rom)
    original = rom.read_bytes()
    script = open_game_cheats() + ',70:b,80:savestate'
    log = run(data, script, 100, rom, extra={'POCKET_MOUSE': '60:20:121:c'})
    assert (data / 'states/diagnostic.gba.armgba.ss').exists(), ('in-game pointer CLOSE did not close one page', log[-4000:])
    assert rom.read_bytes() == original

    data = root / 'ds'
    (data / 'roms').mkdir(parents=True)
    (data / 'cheats/import').mkdir(parents=True)
    rom = data / 'roms/diagnostic.nds'
    shutil.copy(diagnostics / 'diagnostic.nds', rom)
    original = rom.read_bytes()
    (data / 'cheats/import/sample.cht').write_text(
        'cheats = 2\n'
        'cheat0_desc = "Imported DS"\n'
        'cheat0_code = "02000000 0000002A+02000004 0000002B"\n'
        'cheat0_enable = true\n'
        'cheat1_desc = "Bad"\n'
        'cheat1_code = "82025838 FFFF"\n')
    # Library B options -> CHEATS -> IMPORT -> first file -> imported cheat ON -> master ON.
    script = '10:b,20:down,30:down,40:a,50:down,60:down,70:a,80:a,90:a,100:up,110:up,120:up,130:a'
    log = run(data, script, 160)
    assert 'Import: 1 added OFF, 0 duplicates, 1 bad cheat' in log, log
    assert 'Cheat 1 ON saved' in log and 'Cheat master ON saved' in log, log
    cheat_store = store(data, rom)
    saved = cheat_store.read_text()
    assert 'Imported DS' in saved and '02000000 0000002A\n02000004 0000002B' in saved
    assert 'Bad' not in saved and settings(data)['cheats_enabled'] == '1'
    # DS needs need_fullpath: identity still comes from streaming the unchanged original ROM.
    log = run(data, frames=6, rom=rom)
    assert f'ROM CRC {zlib.crc32(original):08x}' in log and 'core reset, applied 1 enabled entries' in log, log
    assert rom.read_bytes() == original

print('PASS SDL GBA/DS cheat menus, pointer open/back/close and remove/cancel/confirm, persistence, import, resume/restart and core wiring')

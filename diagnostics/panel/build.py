"""Re-use an existing Tab5 IDF build's libraries with a separate, minimal app_main.
No changes to the normal project, SDK, partition table, application or build cache.
"""
import argparse
import json
import shlex
import subprocess
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parents[1]
build = root / "build"
cli=argparse.ArgumentParser(description=__doc__)
modes=cli.add_mutually_exclusive_group()
modes.add_argument("--gray-once",action="store_true")
modes.add_argument("--load",choices=("565","888"))
cli.add_argument("--serialize",action="store_true",help="alternate overlapping and sequential PSRAM writes")
args=cli.parse_args()
if args.serialize and not args.load:
    cli.error("--serialize requires --load")
gray=args.gray_once
out = root / ("private/panel_gray" if gray else "private/panel_diag")
if args.load:
    out=root/"private"/("panel_load"+args.load+("_serial" if args.serialize else ""))
out.mkdir(parents=True, exist_ok=True)
def run(args):
    subprocess.run(args, cwd=build, check=True)

db = json.loads((build/'compile_commands.json').read_text())
compile_cmd = shlex.split(next(i['command'] for i in db if Path(i['file'])==root/'main/main.c'))
compile_cmd[compile_cmd.index('-o')+1]=str(out/'panel_diag.o')
compile_cmd[compile_cmd.index('-c')+1]=str(here/'panel_diag.c')
if args.serialize:compile_cmd.append("-DLOAD_SERIAL=1")
if gray:compile_cmd.append("-DPANEL_GRAY_ONCE=1")
if args.load:
    data=(root/"main/pattern.jpg").read_bytes()
    (out/"load_fixture.h").write_text("static const uint8_t fixture[]={"+",".join(map(str,data))+"};\n")
    compile_cmd.extend(["-DPANEL_LOAD="+args.load,"-I",str(out)])
run(compile_cmd)
commands = subprocess.check_output(['ninja','-t','commands'],cwd=build,text=True).splitlines()
line = next(line for line in commands if ' -o tab5_vnc.elf ' in line)
link = shlex.split(line.split(' && ')[1])
assert link[0].endswith('g++') and link.count('esp-idf/main/libmain.a')==1
link[link.index('esp-idf/main/libmain.a')]=str(out/'panel_diag.o')
link[link.index('-o')+1]=str(out/'panel_diag.elf')
ignore={'esp-idf/ax900/libax900.a','-Wl,--wrap=lvgl_port_add_disp_dsi',
        '-Wl,--wrap=esp_lcd_new_panel_dpi','-Wl,--wrap=esp_lcd_touch_get_data'}
link=[str('-Wl,--Map='+str(out/'panel_diag.map')) if a.startswith('-Wl,--Map=') else a
      for a in link if a not in ignore]
if args.load:
    link.append("-Wl,--wrap=esp_lcd_new_panel_dpi")
    # Instrument a private copy of the IDF source. The standard driver only
    # prints from the ISR, which can lose events on a busy USB console.
    dpi=next(i for i in db if i['file'].endswith('/esp_lcd_panel_dpi.c'))
    original=Path(dpi['file'])
    text=original.read_text()
    marker='if (intr_status & MIPI_DSI_BRG_LL_EVENT_UNDERRUN) {'
    assert text.count(marker)==1
    patched=out/'diag_dpi.c'
    patched.write_text(text.replace(marker,marker+"""
        extern uint32_t diag_underruns;
        __atomic_fetch_add(&diag_underruns,1u,__ATOMIC_RELAXED);"""))
    cc=shlex.split(dpi['command'])
    cc[cc.index('-o')+1]=str(out/'diag_dpi.o')
    cc[cc.index('-c')+1]=str(patched)
    run(cc+['-I',str(original.parent)])
    link.insert(1,str(out/'diag_dpi.o'))
run(link)
line=next(line for line in commands if ' elf2image ' in line and 'tab5_vnc.bin' in line)
image=shlex.split(line.split(' && ')[1])
output=out/'panel_diag.bin'
image=image[:image.index('-o')]+['-o',str(output),str(out/'panel_diag.elf')]
run(image)
blob=output.read_bytes()
assert (b'GRAY_READY' in blob)==gray
assert (b'LOAD_READY' in blob)==bool(args.load)
assert b'DARKLCD' in blob and len(blob)<0xa00000
assert all(token not in blob for token in [b'Turbo GCM', b'Connection form ready', b'AX900 UDP test', b'T5-vid02'])
print(f'Built {output} ({len(blob)} bytes)')

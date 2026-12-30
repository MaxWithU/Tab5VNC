"""Build a separate dark self-test against the production renderer. No flashing."""
from pathlib import Path
import json, shlex, subprocess
root=Path(__file__).resolve().parents[2]
build=root/'build'
out=root/'private/rgb565/dark'
out.mkdir(exist_ok=True,parents=True)
db=json.loads((build/'compile_commands.json').read_text())
cc=shlex.split(next(i['command'] for i in db if Path(i['file'])==root/'main/main.c'))
assert not any('TAB5_UDP_PROBE' in arg for arg in cc)
obj=out/'render.o'
cc[cc.index('-o')+1]=str(obj)
subprocess.run(cc+['-DTAB5_DARK_RENDER_CHECK=1','-DTAB5_PANEL_BITS=16'],cwd=build,check=True)
lines=subprocess.check_output(['ninja','-t','commands'],cwd=build,text=True).splitlines()
cmd=shlex.split(next(l for l in lines if ' -o tab5_vnc.elf ' in l).split(' && ')[1])
assert cmd[0].endswith('g++') and cmd.count('esp-idf/main/libmain.a')==1
cmd[cmd.index('esp-idf/main/libmain.a')]=str(obj)
cmd.insert(1,str(next((build/'esp-idf/main').rglob('pattern.jpg.S.obj'))))
cmd[cmd.index('-o')+1]=str(out/'render.elf')
cmd=['-Wl,--Map='+str(out/'render.map') if a.startswith('-Wl,--Map=') else a for a in cmd]
subprocess.run(cmd,cwd=build,check=True)
image=shlex.split(next(l for l in lines if ' elf2image ' in l and 'tab5_vnc.bin' in l).split(' && ')[1])
subprocess.run(image[:image.index('-o')]+['-o',str(out/'render.bin'),str(out/'render.elf')],cwd=build,check=True)
blob=(out/'render.bin').read_bytes()
assert b'DARK_RENDER ready' in blob and b'Panel RGB565' in blob
assert all(x not in blob for x in [b'Connection form ready',b'UDPTEST',b'Turbo authenticated channel',b'Starting network'])
print('Verified independent dark RGB565 self-test image')

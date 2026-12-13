"""Snapshot the local project simulator's settled readings for offline use. Run with Python and MinGW g++."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json, subprocess, re, csv, hashlib, os
root = Path(__file__).resolve().parents[1]
src = root.parent
sim = src / 'tools/sim'
ino = src / 'firmware/diode_tester/diode_tester.ino'
out = root / 'verification'
fw = ino.read_text(encoding='utf-8')
data = {'version': re.search(r'VERSION\[\]\s*=\s*"([^"]+)', fw)[1], 'lib': {}, 'sample': {}, 'sweep': {}}
for key,n,vector in re.findall(r'\{\s*"(\w+)",\s*(\d+),\s*\{([\d, ]+)\s*\}',fw.split('const Chip CHIPS[]')[1].split('};')[0]):
    v = [float(x)/100 if int(x)!=255 else None for x in vector.split(',')]
    assert len(v)==int(n)
    data['lib'][key.upper()]=v
    path = src/'data'/(key+'_multimeter.csv')
    if path.is_file():
        data['sample'][key.upper()] = [None if r['vf_V']=='OL' else float(r['vf_V']) for r in csv.DictReader(path.open())]
assert len(data['lib'])>=8
nodes = 'D9 N1 N2 N3 PIN1 E C P5 P6 OUT'.split()
meta = {str(p.relative_to(src)):hashlib.sha256(p.read_bytes()).hexdigest() for p in [ino,sim/'sim_main.cpp',sim/'mock/Arduino.h',sim/'mock/EEPROM.h',*sorted((src/'data').glob('*_multimeter.csv'))]}
(out/'inputs.json').write_text(json.dumps(meta,indent=2))
env = {k:v for k,v in os.environ.items() if k not in 'FAULT DUT R1_ACT VCC_ACT VOS R6E R7E R8E R9E'.split()}
with TemporaryDirectory(dir=out) as tmp:
    binary = Path(tmp)/'tester.exe'
    subprocess.run(['g++','-std=gnu++11','-O1','-w','-I'+str(sim/'mock'),'-include','Arduino.h','-x','c++',str(ino),'-x','none',str(sim/'sim_main.cpp'),'-o',str(binary)],check=True)
    for dut in ('1n4148','schottky','led','open','short','reverse','r1000'):
        commands = ['!dut '+dut]
        for i in range(1,32):
            commands += [f'set {i/20:.2f}','!truth']+['!v '+k for k in nodes]
        res = subprocess.run([str(binary)],input='\n'.join(commands)+'\n',capture_output=True,text=True,env=env,check=True,timeout=30).stdout
        assert 'r1=324.000' in res and 'vcc=5100' in res
        rows = []
        for line in res.splitlines():
            if re.match(r'^\d.+,nan,',line):
                cur,_,vf = line.split(',')
                rows.append([float(cur),float(vf)])
            elif line.startswith('!truth '):
                rows[-1].extend(float(v) for v in re.findall(r'=([-\d.]+)',line))
            elif line.startswith('!v '):
                rows[-1].append(float(line.split()[1]))
        assert len(rows)==31 and all(len(row)==14 for row in rows)
        data['sweep'][dut]=rows
        print(dut,rows[1][:4],rows[19][:4])
with (out/'diode_sweeps.csv').open('w',newline='') as fp:
    w=csv.writer(fp)
    w.writerow(['model','command_mA','reported_mA','adc_V','true_sim_mA','true_sim_V']+nodes)
    for k,rows in data['sweep'].items():
        for i,row in enumerate(rows):w.writerow([k,(i+1)/20,*row])
(root/'support/bench-data.json').write_text(json.dumps(data,separators=(',',':')))
print(data['version'], data['lib'].keys(), data['sample'].keys())

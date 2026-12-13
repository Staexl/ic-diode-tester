from pathlib import Path
base=Path(__file__).resolve().parent
html=(base/'shell.html').read_text(encoding='utf-8-sig')
js='\n'.join((base/(p+'.js')).read_text(encoding='utf-8-sig') for p in ['model','drawing','mux','interface','actions'])
html=html.replace('__SCRIPTS__',js).replace('__DATA__',(base/'bench-data.json').read_text())
(base.parent/'submission/IC_Diode_Tester.html').write_text(html,encoding='utf-8')

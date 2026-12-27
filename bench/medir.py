"""Medições da arena a partir dos registros do apresentador instrumentado."""
import csv, re, sys, statistics as st
from pathlib import Path
out=Path(sys.argv[1])
runs=[Path(n) for n in sys.argv[2:]]
def num(x):return f'{x:.3f}'.replace('.',',')
with (out/'Tiamat-720p.csv').open('w',encoding='utf-8-sig',newline='') as stream:
 wr=csv.writer(stream,delimiter=';')
 wr.writerow(['Teste','Intervalo após HUD','Quadro do executor','Tempo acumulado (ms)','Duração (ms)','Após captura'])
 for run in runs:
  log=run.read_text(errors='replace')
  assert 'DONE 160' in log and 'Output size 1280x720' in log and 'Device lost' not in log,run
  start=int(re.search(r'^ARENA (\d+)',log,re.M)[1])
  times={int(i)-start:int(t) for i,t in re.findall(r'^PACE (\d+) (\d+)',log,re.M)}
  elapsed=[(times[k]-times[0])/1e6 for k in range(161)]
  dt=[elapsed[i]-elapsed[i-1] for i in range(1,161)]
  assert min(dt)>0
  caps=[int(x)-start for x in re.findall(r'shot_(\d+).ppm',log)]
  for i in range(1,161):wr.writerow([run.stem,i,start+i,num(elapsed[i]),num(dt[i-1]),'sim' if i-1 in caps else ''])
  print(run.stem, 'FPS',num(160000/elapsed[-1]), 'media',num(st.mean(dt)), 'mediana',num(st.median(dt)),'p95',num(sorted(dt)[151]), 'excluindo capturas',num(1000/st.mean(v for i,v in enumerate(dt) if i not in caps)), 'quadros', [start+k for k in caps])

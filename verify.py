import csv,math
from pathlib import Path
from scipy.stats import ncx2
from cmath import exp
root=Path(__file__).parent
rows=list(csv.DictReader((root/'results.csv').open()))
assert len(rows)==60
errors=[]
for row in rows:
    if row['method'] not in ['Energy','Coherent']:continue
    rho=10**(float(row['snr_db'])/10) if row['snr_db'] else 0
    phase=float(row['step_rad'])
    if row['method']=='Energy':
        df,lam=42,42*rho
    else:
        df,lam=6,6*rho*abs(sum(exp(1j*k*phase) for k in range(7)))**2/7
    theory=ncx2.sf(2*float(row['threshold']),df,lam)
    se=math.sqrt(theory*(1-theory)/int(row['trials']))
    errors.append(abs(theory-float(row['probability']))/se)
assert len(errors)==30 and max(errors)<5
print('30 analytic checks. Maximum standardized deviation',max(errors))

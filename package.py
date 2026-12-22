from pathlib import Path
import base64,hashlib,zipfile
d=Path(__file__).parent.resolve()
html=(d/'paper.template.html').read_text(encoding='utf-8-sig')
assert html.count('FIGURE')==1
(d/'IU8LMC-PrimeSync.html').write_text(html.replace('FIGURE','data:image/png;base64,'+base64.b64encode((d/'figure.png').read_bytes()).decode()),encoding='utf8')
names='README.md study.py verify.py requirements.txt results.csv figure.png paper.template.html IU8LMC-PrimeSync.html package.py'.split()
(d/'SHA256SUMS').write_text(''.join(hashlib.sha256((d/n).read_bytes()).hexdigest()+'  '+n+'\n' for n in names))
with zipfile.ZipFile(d/'IU8LMC-PrimeSync-v0.1.zip','w',zipfile.ZIP_DEFLATED) as z:
    for n in names+['SHA256SUMS']:z.write(d/n,n)

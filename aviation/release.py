"""Validate the actual Wasm binary and package only the public site."""
from pathlib import Path
import subprocess,sys,hashlib,json,zipfile
root=Path(__file__).resolve().parent
site=root/'site'
names=['index.html','engine.wasm','app.css','app.js','i18n.js','fleet.js','synth.js','output.js','license.txt','icon.svg','_headers','dive.html','dive.js','track.js','A.wav','B.wav','C.wav','D.wav']
def verify(report,binary,fleet):
    if not report['pass'] or hashlib.sha256(binary).hexdigest()!=report['sha256']:
        raise ValueError('Failed or stale LIMIT test')
    expected={(i,p['id'],p['num'],r,l) for i,p in enumerate(fleet) for r in (0,1) for l in (0,1)}
    if not expected or len(report['results'])!=len(expected) or report['total']!=len(expected):
        raise ValueError('Incomplete test matrix')
    for result in report['results']:
        key=tuple(result[x] for x in ('i','id','num','rapid','lite'))
        expected.remove(key)
        legs=result['legs']
        if not result['pass'] or [x['stage'] for x in legs]!=[-1,0,1] or any(x['cuts']!=0 for x in legs):
            raise ValueError(f'LIMIT or invalid stage: {key}')
    if expected:raise ValueError('Missing tests')
def release(out,run=True):
    if run:subprocess.run(['node',str(root/'check-mics.cjs')],check=True)
    if run:subprocess.run(['node',str(root/'check-shift.cjs')],check=True)
    if run:subprocess.run(['node',str(root/'check-climb.cjs')],check=True)
    files={n:(site/n).read_bytes() for n in names}
    fleet=json.loads(files['fleet.js'].decode('utf8').strip()[12:-1])
    verify(json.loads((root/'climb-report.json').read_text()),files['engine.wasm'],fleet)
    with zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED,compresslevel=9) as z:
        for n,b in files.items():z.writestr(n,b)
    with zipfile.ZipFile(out) as z:
        if z.testzip() is not None:raise ValueError('Invalid archive')
    print(out)
if __name__=='__main__':release(Path(sys.argv[1]) if len(sys.argv)>1 else root/'Deploy.zip')

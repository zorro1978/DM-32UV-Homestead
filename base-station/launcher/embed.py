from pathlib import Path
import hashlib
p=Path(__file__).resolve().parent
b=(p.parent/'Homestead-Base-Station.html').read_bytes()
lines=['#pragma once', '#define APP_DIR L"homestead-base-'+hashlib.sha256(b).hexdigest()[:16]+'"','static const unsigned char app_html[] = {']
for i in range(0,len(b),24): lines.append(','.join(str(x) for x in b[i:i+24])+',')
lines.append('};')
(p/'embedded.h').write_text('\n'.join(lines)+'\n')

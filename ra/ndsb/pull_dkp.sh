# Pull devkitpro/devkitarm:20241104 (nds-bootstrap's CI image) without Docker and unpack its
# /opt/devkitpro into ~/dkp-20241104, apart from the system's devkitPro (used by the 3DS menu).
set -e
IMG=devkitpro/devkitarm TAG=20241104 OUT=~/dkp-20241104 TMP=~/dkp-pull
mkdir -p $TMP $OUT && cd $TMP
TOKEN=$(curl -s "https://auth.docker.io/token?service=registry.docker.io&scope=repository:$IMG:pull" | python3 -c 'import sys,json;print(json.load(sys.stdin)["token"])')
H="Authorization: Bearer $TOKEN"
ACC="Accept: application/vnd.oci.image.index.v1+json, application/vnd.docker.distribution.manifest.list.v2+json, application/vnd.docker.distribution.manifest.v2+json, application/vnd.oci.image.manifest.v1+json"
curl -s -H "$H" -H "$ACC" https://registry-1.docker.io/v2/$IMG/manifests/$TAG > m0.json
DIG=$(python3 - <<'PY'
import json
m=json.load(open('m0.json'))
if 'manifests' in m:
    for x in m['manifests']:
        p=x.get('platform',{})
        if p.get('architecture')=='amd64' and p.get('os')=='linux': print(x['digest']); break
else: print('')
PY
)
if [ -n "$DIG" ]; then curl -s -H "$H" -H "$ACC" https://registry-1.docker.io/v2/$IMG/manifests/$DIG > m1.json; else cp m0.json m1.json; fi
python3 -c 'import json;[print(l["digest"],l["size"]) for l in json.load(open("m1.json"))["layers"]]' > layers.txt
cat layers.txt
while read d s; do
  f=${d#sha256:}.tgz
  [ -s $f ] || curl -sL -H "$H" https://registry-1.docker.io/v2/$IMG/blobs/$d -o $f
  tar -xzf $f -C $OUT --wildcards 'opt/devkitpro/*' 2>/dev/null || true
done < layers.txt
ls $OUT/opt/devkitpro; ls $OUT/opt/devkitpro/libnds/include/nds | head; $OUT/opt/devkitpro/devkitARM/bin/arm-none-eabi-gcc --version | head -1

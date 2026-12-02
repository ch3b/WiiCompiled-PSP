from pathlib import Path
import re

source = Path('/Users/cameronhb/Developer/Wiicompiled/generated/build_shards/base_common')
source /= 'shard_41d9f07bc04ea56898b3e60b.cpp'
body = source.read_text().split('#line 1 "func_8069B748.cpp"', 1)[1].split('#line 1 "func_', 1)[0]
body = re.sub(r'^#include "(abi_bridge|memory|ppc_runtime|recomp_mod_loader)\.h"\n',
              '', body, flags=re.M)
Path(__file__).with_name('source-control.h').write_text(body)

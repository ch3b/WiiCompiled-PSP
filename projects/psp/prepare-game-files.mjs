import { readFile, mkdir, writeFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { join } from 'node:path';
import { validateGameFile } from '../../web/game-files.js';
import { buildRelImage } from '../../web/rel-image.js';

const root = fileURLToPath(new URL('../../', import.meta.url));
const output = join(root, 'build-psp', 'game-files');
const dolPath = join(root, 'Assets', 'main.dol');
const relPath = join(root, 'Assets', 'StaticR.rel');
const [dol, rel] = await Promise.all([
    readFile(dolPath).then(buffer => Uint8Array.from(buffer).buffer),
    readFile(relPath).then(buffer => Uint8Array.from(buffer).buffer),
]);
await Promise.all([validateGameFile('main.dol', dol), validateGameFile('StaticR.rel', rel)]);
const { image } = buildRelImage(rel);
await mkdir(output, { recursive: true });
await writeFile(join(output, 'main.dol'), new Uint8Array(dol));
await writeFile(join(output, 'StaticR.linked.rel'), new Uint8Array(image));
console.log('Prepared local PAL DOL and linked REL for the PSP boot loader.');

// Shared files on the server's own disk, shaped like Cloudflare's R2 (put, get, delete).
import { mkdir, readFile, writeFile, rm } from 'node:fs/promises';
import { join } from 'node:path';

export function folder(dir) {
  const at = key => { if (!/^[\w-]{10,80}$/.test(key)) throw new Error('bad key'); return join(dir, key); };
  return {
    async put(key, bytes) { await mkdir(dir, { recursive: true }); await writeFile(at(key), new Uint8Array(bytes)); },
    async get(key) { try { const b = await readFile(at(key)); return { arrayBuffer: async () => b }; } catch { return null; } },
    async delete(key) { await rm(at(key), { force: true }); }
  };
}

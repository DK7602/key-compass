// Cloudflare stand-ins for testing the server on any computer: Node's built-in SQLite for D1, memory for R2.
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';

const here = path.dirname(fileURLToPath(import.meta.url));

export function makeEnv({ database = ':memory:', vars = {} } = {}) {
    const sqlite = new DatabaseSync(database);
    sqlite.exec(fs.readFileSync(path.join(here, '..', 'schema.sql'), 'utf8'));

    // just enough of the D1 API for the server: prepare / bind / first / all / run / batch
    class Statement {
        constructor(sql, params = []) { this.sql = sql; this.params = params; }
        bind(...params) { return new Statement(this.sql, params); }
        exec() {
            const s = sqlite.prepare(this.sql);
            if (/^\s*SELECT|\bRETURNING\b/i.test(this.sql)) {
                const results = s.all(...this.params);
                return { success: true, results, meta: { changes: /^\s*SELECT/i.test(this.sql) ? 0 : results.length } };
            }
            const r = s.run(...this.params);
            return { success: true, results: [], meta: { changes: Number(r.changes) } };
        }
        async first() { const r = this.exec().results; return r.length ? r[0] : null; }
        async all() { return this.exec(); }
        async run() { return this.exec(); }
    }

    // just enough of the R2 API: put (checking sha256 like R2 does) / get / delete / list
    const objects = new Map();
    const BLOBS = {
        async put(key, value, options = {}) {
            const bytes = Buffer.from(await new Response(value).arrayBuffer());
            if (options.sha256 && crypto.createHash('sha256').update(bytes).digest('hex') !== options.sha256)
                throw new Error('put: The SHA-256 checksum you specified did not match what we received.');
            objects.set(key, bytes);
            return { key, size: bytes.length };
        },
        async get(key) {
            const bytes = objects.get(key);
            return bytes ? { key, size: bytes.length, body: new Uint8Array(bytes) } : null;
        },
        async delete(keys) {
            for (const k of Array.isArray(keys) ? keys : [keys]) objects.delete(k);
        },
        async list({ prefix = '', cursor, limit = 1000 } = {}) {
            const all = [...objects.keys()].filter((k) => k.startsWith(prefix)).sort();
            const start = cursor ? Number(cursor) : 0;
            const page = all.slice(start, start + limit);
            const truncated = start + limit < all.length;
            return { objects: page.map((key) => ({ key })), truncated, cursor: truncated ? String(start + limit) : undefined };
        },
    };

    const env = {
        DB: {
            prepare: (sql) => new Statement(sql),
            async batch(statements) {
                sqlite.exec('BEGIN');
                try {
                    const out = statements.map((s) => s.exec());
                    sqlite.exec('COMMIT');
                    return out;
                } catch (e) {
                    sqlite.exec('ROLLBACK');
                    throw e;
                }
            },
        },
        BLOBS,
        ...vars,
    };
    return { env, sqlite, objects };
}

// Grabber Audio Cloud - a Cloudflare Worker in front of a D1 database (see ../schema.sql) and an R2 bucket.
// One cloud for Song Savant, Groove Grabber, Sample Snagger, Key Compass and Koolaid Man (docs/CLOUD-PLAN.md).
// Grown out of Key Compass's sync server: the same codes, the same "changes since" and "put with the rev you changed".
//
// Every computer that knows the same sync code shares one account. The apps send the code as
// "Authorization: Bearer <code>" (or "auth" in the JSON) and always get JSON back with "ok": true or false
// ("error" says why), except /v1/blob/get, which answers with the file's bytes.
//
//   POST /v1/create        make the account for a new code (fine to repeat)
//   POST /v1/join          check a code typed on another computer: { ok, seq } or { ok: false, error: "unknown-code" }
//   POST /v1/changes       { since, apps? }  ->  { seq, items: [...], more }   what changed after change number 'since'
//                          (apps: only those apps' items, e.g. ["ss", "gg"]; devices always come)
//   POST /v1/put           { kind, id, baseRev, name, modified, device, deleted, data, blobs? }  ->  { rev, seq }
//                          or { ok: false, error: "conflict", item } when another computer saved first
//                          or { ok: false, error: "missing-blob", missing: [...] } (upload the files first)
//   POST /v1/blob/put      the file's bytes as the body, its SHA-256 (hex) in "X-Blob-Hash"  ->  { size, existed }
//   POST /v1/blob/has      { hashes: [...] }  ->  { have: [...] }      (which files the cloud already has)
//   POST /v1/blob/get      { hash }  ->  the bytes (application/octet-stream), or JSON { ok: false, error }
//   POST /v1/blob/delete   { hash }  ->  { ok } or { ok: false, error: "in-use" }
//   POST /v1/usage         { items, bytes, quota }
//   POST /v1/forget        delete the account and everything in it, files too
//   GET  /v1/health        { ok, version }
//
// Once a day (the cron in wrangler.toml) files nothing has used for BLOB_GRACE_DAYS are removed.

export const VERSION = 1;
const CODE_ALPHABET = /^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{20}$/;
const ID_PATTERN = /^[A-Za-z0-9_.-]{1,64}$/;
const HASH_PATTERN = /^[0-9a-f]{64}$/;

// Every kind of thing the apps keep, and which app it belongs to. A new kind is added here (and to the plan).
export const KINDS = {
    'device':        'all',    // a computer: name, home or away, the apps it has, the drives it knows
    'ss.library':    'ss',     // Song Savant: the home PC's instruments and presets (a list; usually a blob)
    'ss.song':       'ss',     // Song Savant: a saved song
    'gg.library':    'gg',     // Groove Grabber: the home PC's measured sounds and FX catalog (a list; usually a blob)
    'gg.kit':        'gg',     // Groove Grabber: a saved kit (its picks, tuning, fit...)
    'gg.packed':     'gg',     // Groove Grabber: a kit packed for the trip (its pads, as blobs)
    'gg.groove':     'gg',     // Groove Grabber: a My Groove, SAUCE edits
    'km.drops':      'km',     // Koolaid Man: the drops and transitions planned for a Song Savant song
    'snag.sample':   'snag',   // Sample Snagger: a snag sent home (its audio is a blob)
    'kc.song':       'kc',     // Key Compass: a song
    'kc.favourites': 'kc',     // Key Compass: the starred progressions
};

const MAX_BODY = 1_600_000;          // bytes of JSON in one request
const MAX_DATA = 1_500_000;          // characters of an item's data (D1 rows are limited to 2 MB): bigger goes in a blob
const MAX_ITEMS = 20_000;            // things per account
const MAX_BLOBS_PER_ITEM = 200;      // files one item can use (a packed 32-sound kit plus its Song FX is about 40)
const MAX_BLOB = 100_000_000;        // bytes in one file (Cloudflare's own limit for one request on the free plan)
const QUOTA = 8_000_000_000;         // bytes of files per account (R2's free amount is 10 GB)
const GRACE_DAYS = 30;               // a file nothing uses is kept this long (an upload waiting for its item, an undo)
const PAGE_ITEMS = 100;              // items per /changes answer
const PAGE_BYTES = 3_000_000;        // ... or this much data, whichever comes first
const DAY = 86_400_000;

export default {
    async fetch(request, env) {
        try {
            return await handle(request, env);
        } catch (e) {
            console.error('unhandled', e && e.stack || e);
            return json({ ok: false, error: 'server-error' }, 500);
        }
    },

    async scheduled(event, env, ctx) {
        ctx.waitUntil(cleanUp(env, Date.now()));
    },
};

function limits(env) {
    // (the tests make these small; Cloudflare uses the numbers above)
    return {
        quota: Number(env.QUOTA_BYTES) || QUOTA,
        maxBlob: Number(env.MAX_BLOB_BYTES) || MAX_BLOB,
        graceMs: (env.BLOB_GRACE_DAYS !== undefined ? Number(env.BLOB_GRACE_DAYS) : GRACE_DAYS) * DAY,
    };
}

async function handle(request, env) {
    const url = new URL(request.url);

    if (request.method === 'GET' && (url.pathname === '/' || url.pathname === '/v1/health'))
        return json({ ok: true, service: 'grabber-audio-cloud', version: VERSION });

    if (request.method !== 'POST' || !url.pathname.startsWith('/v1/'))
        return json({ ok: false, error: 'not-found' }, 404);

    // a file upload: the body is the file, not JSON
    if (url.pathname === '/v1/blob/put')
        return putBlob(request, env);

    const length = Number(request.headers.get('Content-Length') || 0);
    if (length > MAX_BODY)
        return json({ ok: false, error: 'too-big' });

    let body = {};
    const text = await request.text();
    if (text.length > MAX_BODY)
        return json({ ok: false, error: 'too-big' });
    if (text.trim()) {
        try { body = JSON.parse(text); } catch { return json({ ok: false, error: 'bad-json' }); }
    }
    if (typeof body !== 'object' || body === null || Array.isArray(body))
        return json({ ok: false, error: 'bad-json' });

    const code = codeFrom(request, body);
    if (!code)
        return json({ ok: false, error: 'bad-code' });

    const account = await accountId(code);
    const db = env.DB;
    const now = Date.now();

    switch (url.pathname) {
        case '/v1/create': {
            const res = await db.prepare('INSERT OR IGNORE INTO accounts (id, seq, created, last_seen, blob_bytes) VALUES (?1, 0, ?2, ?2, 0)')
                                .bind(account, now).run();
            return json({ ok: true, created: (res.meta && res.meta.changes) > 0 });
        }

        case '/v1/join': {
            const row = await touch(db, account, now);
            return row ? json({ ok: true, seq: row.seq }) : json({ ok: false, error: 'unknown-code' });
        }

        case '/v1/changes': {
            const row = await touch(db, account, now);
            if (!row) return json({ ok: false, error: 'unknown-code' });
            const since = toInt(body.since, 0);
            const apps = Array.isArray(body.apps) ? body.apps.map(String).filter((a) => /^[a-z]{1,8}$/.test(a)).slice(0, 10) : null;
            let results;
            if (apps && apps.length > 0) {
                const list = ['all', ...apps];
                const marks = list.map((_, i) => '?' + (i + 4)).join(', ');
                ({ results } = await db.prepare(
                    'SELECT kind, id, app, name, rev, seq, modified, device, deleted, data FROM items ' +
                    `WHERE account = ?1 AND seq > ?2 AND app IN (${marks}) ORDER BY seq LIMIT ?3`)
                    .bind(account, since, PAGE_ITEMS + 1, ...list).all());
            } else {
                ({ results } = await db.prepare(
                    'SELECT kind, id, app, name, rev, seq, modified, device, deleted, data FROM items ' +
                    'WHERE account = ?1 AND seq > ?2 ORDER BY seq LIMIT ?3').bind(account, since, PAGE_ITEMS + 1).all());
            }
            const items = [];
            let bytes = 0;
            for (const r of results.slice(0, PAGE_ITEMS)) {
                if (items.length > 0 && bytes + r.data.length > PAGE_BYTES) break;
                bytes += r.data.length;
                items.push(itemOut(r));
            }
            const more = items.length < results.length;
            return json({ ok: true, seq: more ? items[items.length - 1].seq : row.seq, items, more });
        }

        case '/v1/put':
            return putItem(db, account, body, now);

        case '/v1/blob/has': {
            if (!await accountExists(db, account)) return json({ ok: false, error: 'unknown-code' });
            const hashes = Array.isArray(body.hashes) ? body.hashes.map(String).filter((h) => HASH_PATTERN.test(h)).slice(0, 500) : [];
            return json({ ok: true, have: await blobsThere(db, account, hashes) });
        }

        case '/v1/blob/get': {
            if (!await accountExists(db, account)) return json({ ok: false, error: 'unknown-code' });
            const hash = String(body.hash || '');
            if (!HASH_PATTERN.test(hash)) return json({ ok: false, error: 'bad-hash' });
            const object = await env.BLOBS.get(`${account}/${hash}`);
            if (!object) return json({ ok: false, error: 'no-blob' });
            return new Response(object.body, {
                headers: { 'Content-Type': 'application/octet-stream', 'Content-Length': String(object.size),
                           'X-Blob-Hash': hash, 'Cache-Control': 'no-store' },
            });
        }

        case '/v1/blob/delete': {
            if (!await accountExists(db, account)) return json({ ok: false, error: 'unknown-code' });
            const hash = String(body.hash || '');
            if (!HASH_PATTERN.test(hash)) return json({ ok: false, error: 'bad-hash' });
            const used = await db.prepare('SELECT 1 AS x FROM item_blobs WHERE account = ?1 AND hash = ?2 LIMIT 1').bind(account, hash).first();
            if (used) return json({ ok: false, error: 'in-use' });
            await removeBlobs(env, account, [hash]);
            return json({ ok: true });
        }

        case '/v1/usage': {
            const row = await db.prepare('SELECT blob_bytes FROM accounts WHERE id = ?1').bind(account).first();
            if (!row) return json({ ok: false, error: 'unknown-code' });
            const count = await db.prepare('SELECT COUNT(*) AS n FROM items WHERE account = ?1 AND deleted = 0').bind(account).first();
            return json({ ok: true, items: count ? count.n : 0, bytes: row.blob_bytes, quota: limits(env).quota });
        }

        case '/v1/forget': {
            await deleteAllBlobs(env, account);
            await db.batch([
                db.prepare('DELETE FROM item_blobs WHERE account = ?1').bind(account),
                db.prepare('DELETE FROM blobs WHERE account = ?1').bind(account),
                db.prepare('DELETE FROM items WHERE account = ?1').bind(account),
                db.prepare('DELETE FROM accounts WHERE id = ?1').bind(account),
            ]);
            return json({ ok: true });
        }
    }
    return json({ ok: false, error: 'not-found' }, 404);
}

async function putItem(db, account, body, now) {
    const row = await db.prepare('SELECT seq FROM accounts WHERE id = ?1').bind(account).first();
    if (!row) return json({ ok: false, error: 'unknown-code' });

    const kind = String(body.kind || '');
    const app = KINDS[kind];
    const id = String(body.id || '');
    const baseRev = toInt(body.baseRev, -1);
    const deleted = body.deleted ? 1 : 0;
    const name = String(body.name || '').slice(0, 200);
    const device = String(body.device || '').slice(0, 64);
    const modified = toInt(body.modified, now);
    const data = deleted ? '' : String(body.data || '');
    if (!app || !ID_PATTERN.test(id) || baseRev < 0)
        return json({ ok: false, error: 'bad-item' });
    if (data.length > MAX_DATA)
        return json({ ok: false, error: 'too-big' });

    // the files it uses must be in the cloud first (a deleted item uses none)
    const wanted = deleted ? [] : [...new Set((Array.isArray(body.blobs) ? body.blobs : []).map(String))];
    if (wanted.length > MAX_BLOBS_PER_ITEM || wanted.some((h) => !HASH_PATTERN.test(h)))
        return json({ ok: false, error: 'bad-item' });
    if (wanted.length > 0) {
        const have = new Set(await blobsThere(db, account, wanted));
        const missing = wanted.filter((h) => !have.has(h));
        if (missing.length > 0)
            return json({ ok: false, error: 'missing-blob', missing });
    }

    if (baseRev === 0) {
        const count = await db.prepare('SELECT COUNT(*) AS n FROM items WHERE account = ?1').bind(account).first();
        if (count && count.n >= MAX_ITEMS)
            return json({ ok: false, error: 'too-many' });
    }

    // one transaction: take the next change number, then save only if nobody else saved first
    const save = baseRev === 0
        ? db.prepare('INSERT INTO items (account, kind, id, app, name, rev, seq, modified, device, deleted, data) ' +
                     'SELECT ?1, ?2, ?3, ?4, ?5, 1, (SELECT seq FROM accounts WHERE id = ?1), ?6, ?7, ?8, ?9 ' +
                     'WHERE NOT EXISTS (SELECT 1 FROM items WHERE account = ?1 AND kind = ?2 AND id = ?3) RETURNING rev, seq')
             .bind(account, kind, id, app, name, modified, device, deleted, data)
        : db.prepare('UPDATE items SET name = ?4, rev = rev + 1, seq = (SELECT seq FROM accounts WHERE id = ?1), ' +
                     'modified = ?5, device = ?6, deleted = ?7, data = ?8 ' +
                     'WHERE account = ?1 AND kind = ?2 AND id = ?3 AND rev = ?9 RETURNING rev, seq')
             .bind(account, kind, id, name, modified, device, deleted, data, baseRev);
    const results = await db.batch([
        db.prepare('UPDATE accounts SET seq = seq + 1, last_seen = ?2 WHERE id = ?1').bind(account, now),
        save,
    ]);
    const saved = results[1].results && results[1].results[0];
    if (saved) {
        // which files it uses now (what it used before and doesn't any more becomes free to clean up)
        await db.batch([
            db.prepare('DELETE FROM item_blobs WHERE account = ?1 AND kind = ?2 AND id = ?3').bind(account, kind, id),
            ...wanted.map((h) => db.prepare('INSERT OR IGNORE INTO item_blobs (account, kind, id, hash) VALUES (?1, ?2, ?3, ?4)')
                                    .bind(account, kind, id, h)),
        ]);
        return json({ ok: true, rev: saved.rev, seq: saved.seq });
    }

    const current = await db.prepare(
        'SELECT kind, id, app, name, rev, seq, modified, device, deleted, data FROM items WHERE account = ?1 AND kind = ?2 AND id = ?3')
        .bind(account, kind, id).first();
    return json({ ok: false, error: 'conflict', item: current ? itemOut(current) : null });
}

// a file upload: streamed into R2, which checks the bytes match the hash we were told
async function putBlob(request, env) {
    const code = codeFrom(request, {});
    if (!code) return json({ ok: false, error: 'bad-code' });
    const account = await accountId(code);
    const db = env.DB;
    const { quota, maxBlob } = limits(env);

    const row = await db.prepare('SELECT blob_bytes FROM accounts WHERE id = ?1').bind(account).first();
    if (!row) return json({ ok: false, error: 'unknown-code' });
    const hash = String(request.headers.get('X-Blob-Hash') || '').toLowerCase();
    if (!HASH_PATTERN.test(hash)) return json({ ok: false, error: 'bad-hash' });
    const size = Number(request.headers.get('Content-Length'));
    if (!Number.isFinite(size) || size < 0) return json({ ok: false, error: 'no-length' });
    if (size > maxBlob) return json({ ok: false, error: 'too-big', max: maxBlob });

    const there = await db.prepare('SELECT size FROM blobs WHERE account = ?1 AND hash = ?2').bind(account, hash).first();
    if (there) {
        if (request.body) await request.body.cancel();
        return json({ ok: true, size: there.size, existed: true });
    }
    if (row.blob_bytes + size > quota) {
        if (request.body) await request.body.cancel();
        return json({ ok: false, error: 'cloud-full', bytes: row.blob_bytes, quota });
    }

    let object;
    try {
        object = await env.BLOBS.put(`${account}/${hash}`, request.body, { sha256: hash });
    } catch (e) {
        // R2 refuses bytes that don't match the hash
        return json({ ok: false, error: 'hash-mismatch' });
    }
    const stored = object && typeof object.size === 'number' ? object.size : size;
    const now = Date.now();
    await db.batch([
        db.prepare('INSERT OR IGNORE INTO blobs (account, hash, size, created) VALUES (?1, ?2, ?3, ?4)').bind(account, hash, stored, now),
        db.prepare('UPDATE accounts SET blob_bytes = blob_bytes + ?2, last_seen = ?3 WHERE id = ?1').bind(account, stored, now),
    ]);
    return json({ ok: true, size: stored, existed: false });
}

async function blobsThere(db, account, hashes) {
    const have = [];
    for (let i = 0; i < hashes.length; i += 50) {
        const part = hashes.slice(i, i + 50);
        const marks = part.map((_, j) => '?' + (j + 2)).join(', ');
        const { results } = await db.prepare(`SELECT hash FROM blobs WHERE account = ?1 AND hash IN (${marks})`)
                                    .bind(account, ...part).all();
        for (const r of results) have.push(r.hash);
    }
    return have;
}

async function removeBlobs(env, account, hashes) {
    const db = env.DB;
    for (const hash of hashes) {
        const row = await db.prepare('SELECT size FROM blobs WHERE account = ?1 AND hash = ?2').bind(account, hash).first();
        if (!row) continue;
        await env.BLOBS.delete(`${account}/${hash}`);
        await db.batch([
            db.prepare('DELETE FROM blobs WHERE account = ?1 AND hash = ?2').bind(account, hash),
            db.prepare('UPDATE accounts SET blob_bytes = MAX(0, blob_bytes - ?2) WHERE id = ?1').bind(account, row.size),
        ]);
    }
}

async function deleteAllBlobs(env, account) {
    let cursor;
    do {
        const page = await env.BLOBS.list({ prefix: account + '/', cursor, limit: 1000 });
        const keys = page.objects.map((o) => o.key);
        if (keys.length > 0) await env.BLOBS.delete(keys);
        cursor = page.truncated ? page.cursor : undefined;
    } while (cursor);
}

// files nothing has used for the grace period (an upload that never got its item, a kit unpacked, a snag received)
export async function cleanUp(env, now) {
    const db = env.DB;
    const { graceMs } = limits(env);
    const { results } = await db.prepare(
        'SELECT b.account AS account, b.hash AS hash FROM blobs b WHERE b.created <= ?1 AND NOT EXISTS ' +
        '(SELECT 1 FROM item_blobs r WHERE r.account = b.account AND r.hash = b.hash) LIMIT 500').bind(now - graceMs).all();
    for (const r of results)
        await removeBlobs(env, r.account, [r.hash]);
    return results.length;
}

async function accountExists(db, account) {
    return !!(await db.prepare('SELECT 1 AS x FROM accounts WHERE id = ?1').bind(account).first());
}

// the account row, noting (at most hourly, to save database writes) that it is still in use
async function touch(db, account, now) {
    const row = await db.prepare('SELECT seq, last_seen FROM accounts WHERE id = ?1').bind(account).first();
    if (row && now - row.last_seen > 3_600_000)
        await db.prepare('UPDATE accounts SET last_seen = ?2 WHERE id = ?1').bind(account, now).run();
    return row;
}

function codeFrom(request, body) {
    return normaliseCode((request.headers.get('Authorization') || '').replace(/^\s*Bearer\s+/i, '')) || normaliseCode(body.auth);
}

// "kcs7-h3qm 9xd2..." -> "KCS7H3QM9XD2...", or '' if it can't be a code (Key Compass's codes work as they are)
export function normaliseCode(raw) {
    const code = String(raw || '').toUpperCase().replace(/[^0-9A-Z]/g, '');
    return CODE_ALPHABET.test(code) ? code : '';
}

async function accountId(code) {
    const bytes = new TextEncoder().encode('grabber-audio-cloud:' + code);
    const hash = await crypto.subtle.digest('SHA-256', bytes);
    return [...new Uint8Array(hash)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

function itemOut(r) {
    return { kind: r.kind, id: r.id, app: r.app, name: r.name, rev: r.rev, seq: r.seq, modified: r.modified,
             device: r.device, deleted: !!r.deleted, data: r.data };
}

function toInt(v, fallback) {
    const n = Number(v);
    return Number.isFinite(n) ? Math.trunc(n) : fallback;
}

function json(obj, status = 200) {
    return new Response(JSON.stringify(obj), {
        status,
        headers: { 'Content-Type': 'application/json; charset=utf-8', 'Cache-Control': 'no-store' },
    });
}

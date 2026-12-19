// Runs the cloud server (../src/index.js) on this computer, with the stand-ins in fake-env.mjs.
// For testing the server and the apps without Cloudflare:
//   node --no-warnings test/local-server.mjs [port] [database file]          (default 8787, in memory)
// Smaller limits for tests: QUOTA_BYTES, MAX_BLOB_BYTES, BLOB_GRACE_DAYS in the environment.
import http from 'node:http';
import worker from '../src/index.js';
import { makeEnv } from './fake-env.mjs';

const port = Number(process.argv[2] || 8787);
const vars = {};
for (const name of ['QUOTA_BYTES', 'MAX_BLOB_BYTES', 'BLOB_GRACE_DAYS'])
    if (process.env[name] !== undefined) vars[name] = process.env[name];
const { env } = makeEnv({ database: process.argv[3] || ':memory:', vars });

http.createServer(async (req, res) => {
    const chunks = [];
    for await (const c of req) chunks.push(c);
    const body = Buffer.concat(chunks);
    const request = new Request(`http://localhost:${port}${req.url}`, {
        method: req.method,
        headers: req.headers,
        body: req.method === 'GET' || req.method === 'HEAD' ? undefined : body,
    });
    const response = await worker.fetch(request, env);
    const out = Buffer.from(await response.arrayBuffer());
    res.writeHead(response.status, Object.fromEntries(response.headers));
    res.end(out);
}).listen(port, '127.0.0.1', () => console.log(`Grabber Audio Cloud (local) on http://127.0.0.1:${port}`));

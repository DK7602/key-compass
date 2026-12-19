-- Grabber Audio Cloud: the tables in the "grabber-audio-cloud" D1 database (see docs/CLOUD-PLAN.md).
-- Safe to run again (IF NOT EXISTS). The deploy workflow applies it; by hand:
--   npx wrangler d1 execute grabber-audio-cloud --remote --file schema.sql

-- One row per sync code. 'id' is a SHA-256 of the code: the code itself is never stored.
-- 'seq' counts every change in the account, so a computer can ask for "everything after change 41".
-- 'blob_bytes' is how much audio (and other files) the account keeps in R2.
CREATE TABLE IF NOT EXISTS accounts (
    id         TEXT PRIMARY KEY,
    seq        INTEGER NOT NULL DEFAULT 0,
    created    INTEGER NOT NULL,
    last_seen  INTEGER NOT NULL,
    blob_bytes INTEGER NOT NULL DEFAULT 0
);

-- Everything the apps keep: a song, a kit, a groove, a drop plan, a computer ('device'), a home library list...
-- 'app' is who it belongs to ("ss", "gg", "km", "snag", "kc", or "all" for devices), from the kind ("ss.song").
-- 'rev' goes up by one with every saved change; a computer must say which rev it changed (no lost edits).
-- Deleted things stay as a row with deleted = 1 and no data, so the other computers learn about the delete.
CREATE TABLE IF NOT EXISTS items (
    account  TEXT NOT NULL,
    kind     TEXT NOT NULL,
    id       TEXT NOT NULL,
    app      TEXT NOT NULL,
    name     TEXT NOT NULL DEFAULT '',
    rev      INTEGER NOT NULL,
    seq      INTEGER NOT NULL,
    modified INTEGER NOT NULL,
    device   TEXT NOT NULL DEFAULT '',
    deleted  INTEGER NOT NULL DEFAULT 0,
    data     TEXT NOT NULL DEFAULT '',
    PRIMARY KEY (account, kind, id)
);
CREATE INDEX IF NOT EXISTS items_by_seq ON items (account, seq);
CREATE INDEX IF NOT EXISTS items_by_app ON items (account, app, seq);

-- Files kept in R2 (audio, packed kits, big lists), by the SHA-256 of their bytes: the same file is kept once.
CREATE TABLE IF NOT EXISTS blobs (
    account TEXT NOT NULL,
    hash    TEXT NOT NULL,
    size    INTEGER NOT NULL,
    created INTEGER NOT NULL,
    PRIMARY KEY (account, hash)
);

-- Which items use which files. A file nothing uses is removed after a grace period (BLOB_GRACE_DAYS).
CREATE TABLE IF NOT EXISTS item_blobs (
    account TEXT NOT NULL,
    kind    TEXT NOT NULL,
    id      TEXT NOT NULL,
    hash    TEXT NOT NULL,
    PRIMARY KEY (account, kind, id, hash)
);
CREATE INDEX IF NOT EXISTS item_blobs_by_hash ON item_blobs (account, hash);

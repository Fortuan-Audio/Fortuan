-- The community: closed to all but the owner and the addresses the owner invites.
ALTER TABLE accounts ADD COLUMN bio TEXT;
ALTER TABLE accounts ADD COLUMN skills TEXT;
ALTER TABLE accounts ADD COLUMN shown INTEGER;
CREATE TABLE members (email TEXT PRIMARY KEY, at INTEGER NOT NULL);
CREATE TABLE posts (id TEXT PRIMARY KEY, room TEXT NOT NULL, author TEXT NOT NULL, title TEXT NOT NULL, body TEXT NOT NULL, at INTEGER NOT NULL, last INTEGER NOT NULL, hidden INTEGER);
CREATE INDEX posts_room ON posts (room, last);
CREATE TABLE replies (id TEXT PRIMARY KEY, post TEXT NOT NULL, author TEXT NOT NULL, body TEXT NOT NULL, at INTEGER NOT NULL, hidden INTEGER);
CREATE INDEX replies_post ON replies (post, at);
CREATE TABLE items (id TEXT PRIMARY KEY, author TEXT NOT NULL, title TEXT NOT NULL, about TEXT NOT NULL, name TEXT NOT NULL, size INTEGER NOT NULL, preview INTEGER NOT NULL DEFAULT 0, peaks TEXT, link TEXT, at INTEGER NOT NULL, hidden INTEGER);
CREATE INDEX items_author ON items (author);
CREATE TABLE reports (id TEXT PRIMARY KEY, kind TEXT NOT NULL, target TEXT NOT NULL, by TEXT NOT NULL, why TEXT NOT NULL, at INTEGER NOT NULL);
CREATE TABLE blocks (account TEXT NOT NULL, blocked TEXT NOT NULL, PRIMARY KEY (account, blocked));

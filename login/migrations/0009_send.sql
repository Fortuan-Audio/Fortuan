-- One file on its way from one member to another. Only the two computers' handshake is kept, for 15 minutes.
CREATE TABLE direct (id TEXT PRIMARY KEY, sender TEXT NOT NULL, receiver TEXT NOT NULL, name TEXT NOT NULL, size INTEGER NOT NULL, offer TEXT NOT NULL, answer TEXT, until INTEGER NOT NULL);
CREATE INDEX direct_receiver ON direct (receiver);

-- A reserved artist name: one account's alone. Deleting the account frees it.
ALTER TABLE accounts ADD COLUMN artist TEXT;
ALTER TABLE accounts ADD COLUMN artist_key TEXT;
CREATE UNIQUE INDEX accounts_artist ON accounts(artist_key);

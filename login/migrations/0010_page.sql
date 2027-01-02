-- The artist page. visible: 3 everyone (also without an account; the start), 2 members, 1 hidden.
ALTER TABLE accounts ADD COLUMN visible INTEGER;
ALTER TABLE accounts ADD COLUMN credits TEXT;
ALTER TABLE accounts ADD COLUMN studio TEXT;

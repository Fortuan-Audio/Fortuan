-- A sign-in started on the website: the hash of that browser's own cookie.
ALTER TABLE requests ADD COLUMN web TEXT;

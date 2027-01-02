// writes the newest versions into content.json (what the page shows until the live check has run once)
import fs from 'node:fs'; import { collect } from './src/downloads.js';
const c = JSON.parse(fs.readFileSync('content.json')); c.downloads = await collect(c.downloads); fs.writeFileSync('content.json', JSON.stringify(c, null, 1) + '\n');
console.log(c.downloads.fresh, JSON.stringify([c.downloads.win, c.downloads.mac, c.downloads.linux]), c.downloads.news.length);

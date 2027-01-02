// Google, Microsoft, Discord: OAuth with state and PKCE. Apple: state, and its answer comes as a form.
// Their tokens are never kept.
import { address, b64, bytes, str, unb64 } from './util.js';

const claims = t => JSON.parse(new TextDecoder().decode(unb64(t.split('.')[1])));
// The token came straight from the service over TLS, so its claims are read, not re-verified.
const idToken = (t, id, issuer) => { const c = claims(t.id_token); if (c.aud !== id || !issuer.test(c.iss) || !(c.exp * 1000 > Date.now()) || !c.sub) throw new Error('bad token'); return c; };

export const SERVICES = {
  google: {
    name: 'Google', auth: 'https://accounts.google.com/o/oauth2/v2/auth', token: 'https://oauth2.googleapis.com/token', scope: 'openid email',
    async who(t, id) { const c = idToken(t, id, /^(https:\/\/)?accounts\.google\.com$/); return { subject: c.sub, email: c.email_verified === true ? address(c.email) : '', name: str(c.name, 80) }; }
  },
  microsoft: {
    name: 'Microsoft', auth: 'https://login.microsoftonline.com/common/oauth2/v2.0/authorize', token: 'https://login.microsoftonline.com/common/oauth2/v2.0/token', scope: 'openid email',
    // A stranger can set Microsoft's email claim to anybody's address: never join by it.
    async who(t, id) { const c = idToken(t, id, /^https:\/\/login\.microsoftonline\.com\//); return { subject: c.sub, email: '', name: str(c.name, 80) }; }
  },
  discord: {
    name: 'Discord', auth: 'https://discord.com/oauth2/authorize', token: 'https://discord.com/api/oauth2/token', scope: 'identify email',
    async who(t, id, get) { const u = await get('https://discord.com/api/users/@me', t.access_token); if (!u.id) throw new Error('no user'); return { subject: String(u.id), email: u.verified === true ? address(u.email) : '', name: str(u.global_name, 80) }; }
  },
  apple: {
    // Asking for the address makes Apple post its answer (post), and it takes no PKCE.
    name: 'Apple', auth: 'https://appleid.apple.com/auth/authorize', token: 'https://appleid.apple.com/auth/token', scope: 'email', post: true,
    needs: ['ID', 'TEAM', 'KEY_ID', 'KEY'], secret: appleSecret,
    // May be a private relay address: Apple passes mail on only from a sender registered with it.
    async who(t, id) { const c = idToken(t, id, /^https:\/\/appleid\.apple\.com$/); return { subject: c.sub, email: String(c.email_verified) === 'true' ? address(c.email) : '', name: '' }; }
  }
};
// Apple has no fixed secret: one is signed for each use with the key from its developer pages (.p8).
async function appleSecret(env) {
  const pem = env.APPLE_KEY.replace(/\\n|-----[^-]+-----|\s/g, '');
  const key = await crypto.subtle.importKey('pkcs8', unb64(pem), { name: 'ECDSA', namedCurve: 'P-256' }, false, ['sign']);
  const now = Math.floor(Date.now() / 1000), part = v => b64(bytes(JSON.stringify(v)));
  const head = part({ alg: 'ES256', kid: env.APPLE_KEY_ID }) + '.' + part({ iss: env.APPLE_TEAM, iat: now, exp: now + 300, aud: 'https://appleid.apple.com', sub: env.APPLE_ID });
  return head + '.' + b64(await crypto.subtle.sign({ name: 'ECDSA', hash: 'SHA-256' }, key, bytes(head)));
}
export const keys = (env, p) => (SERVICES[p].needs || ['ID', 'SECRET']).map(k => env[p.toUpperCase() + '_' + k]);
export const ready = env => Object.keys(SERVICES).filter(p => keys(env, p).every(Boolean));

export async function identify(env, p, code, verifier, redirect) {
  const s = SERVICES[p], id = keys(env, p)[0], secret = s.secret ? await s.secret(env) : keys(env, p)[1], go = env.FETCH || fetch;
  const call = async (url, init) => { const r = await go(url, { ...init, signal: AbortSignal.timeout(8000) }); if (!r.ok) throw new Error(p + ' ' + r.status); return r.json(); };
  const t = await call(s.token, { method: 'POST', headers: { accept: 'application/json' }, body: new URLSearchParams({ grant_type: 'authorization_code', code, client_id: id, client_secret: secret, redirect_uri: redirect, ...(s.post ? {} : { code_verifier: verifier }) }) });
  return s.who(t, id, (url, tok) => call(url, { headers: { authorization: 'Bearer ' + tok, 'user-agent': 'Fortuan', accept: 'application/json' } }));
}

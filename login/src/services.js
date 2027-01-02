// Google, Microsoft, Discord: OAuth with state and PKCE. Their tokens are never kept.
import { address, str, unb64 } from './util.js';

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
  }
};
export const keys = (env, p) => [env[p.toUpperCase() + '_ID'], env[p.toUpperCase() + '_SECRET']];
export const ready = env => Object.keys(SERVICES).filter(p => keys(env, p).every(Boolean));

export async function identify(env, p, code, verifier, redirect) {
  const s = SERVICES[p], [id, secret] = keys(env, p), go = env.FETCH || fetch;
  const call = async (url, init) => { const r = await go(url, { ...init, signal: AbortSignal.timeout(8000) }); if (!r.ok) throw new Error(p + ' ' + r.status); return r.json(); };
  const t = await call(s.token, { method: 'POST', headers: { accept: 'application/json' }, body: new URLSearchParams({ grant_type: 'authorization_code', code, client_id: id, client_secret: secret, redirect_uri: redirect, code_verifier: verifier }) });
  return s.who(t, id, (url, tok) => call(url, { headers: { authorization: 'Bearer ' + tok, 'user-agent': 'Fortuan', accept: 'application/json' } }));
}

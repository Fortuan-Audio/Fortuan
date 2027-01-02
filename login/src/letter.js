// The sign-in mail: the logo, one button and, under it, the code for when the button cannot work. Dark like Fortuan itself,
// in colours written on each part, so it looks the same in light and dark mail apps.
import { esc } from './util.js';

export function letter(code, computer, link, origin = '', web = false) {
  const where = web ? 'on the sign-in page' : 'in Fortuan';
  const c = `${code.slice(0, 3)} ${code.slice(3)}`;
  const button = link ? `<tr><td style="padding:24px 24px 0"><a href="${esc(link)}" style="display:block;background:#2f6fe6;color:#ffffff;text-decoration:none;border-radius:3px;padding:15px 0;font-size:16px;font-weight:600">Sign in to Fortuan</a></td></tr>
<tr><td style="padding:10px 24px 0;font-size:13px;color:#acacad">Press it on ${esc(computer)}.</td></tr>` : '';
  // A mail app that holds pictures back shows the name in its place.
  const head = origin ? `<img src="${esc(origin)}/logo.png" width="356" alt="Fortuan" style="display:block;width:100%;height:auto;border:0;font-size:22px;font-weight:600;line-height:80px;color:#ffffff">` : '<div style="padding:28px 0;font-size:22px;font-weight:600;color:#ffffff">Fortuan</div>';
  return {
    subject: 'Sign in to Fortuan',
    text: `${link ? `Sign in on ${computer}:\n${link}\n\nButton not working?\n` : ''}Type this code ${where}: ${c}\n\nWorks once, for 15 minutes. Never share it. Not you? Do nothing.`,
    html: `<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta name="color-scheme" content="dark"></head>
<body bgcolor="#0e0f10" style="margin:0;background:#0e0f10;font-family:Inter,system-ui,-apple-system,'Segoe UI',sans-serif">
<table role="presentation" width="100%" cellpadding="0" cellspacing="0" bgcolor="#0e0f10"><tr><td align="center" style="padding:28px 12px">
<table role="presentation" width="100%" cellpadding="0" cellspacing="0" bgcolor="#1e1f20" style="max-width:358px;background:#1e1f20;border:1px solid #2d2e2f;border-radius:3px;text-align:center">
<tr><td bgcolor="#1e1f20">${head}</td></tr>
${button}
<tr><td style="padding:22px 12px 0"><table role="presentation" width="100%" cellpadding="0" cellspacing="0" bgcolor="#0e0f10" style="background:#0e0f10;border-radius:3px;text-align:center">
<tr><td style="padding:14px 12px 16px;font-size:13px;line-height:20px;color:#acacad">${link ? 'Button not working?<br>' : ''}Type this code ${where}<br><span style="display:inline-block;margin-top:8px;font-size:26px;line-height:30px;font-weight:600;letter-spacing:4px;padding-left:4px;color:#e4e4e6">${c}</span></td></tr></table></td></tr>
<tr><td style="padding:16px 24px 22px;font-size:12px;color:#acacad">Works once, for 15 minutes. Never share it.<br>Not you? Do nothing.</td></tr>
</table></td></tr></table></body></html>`
  };
}

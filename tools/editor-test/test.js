// Headless test of data/editor.html against a fake GGKP API. No device needed.
//
//   npm --prefix tools/editor-test install   # once
//   npm --prefix tools/editor-test test
//
// /api/symbols is built from the lookup tables in src/PagesConfig.cpp,
// /api/pages serves data/pages.json, and the PUT validator mirrors the
// slot rules in resolveBinding(). Uses the installed Google Chrome
// (override with CHROME=/path/to/chrome); nothing appears on screen.
// Screenshots go to tools/editor-test/out/.
const http = require('http');
const fs = require('fs');
const path = require('path');
const puppeteer = require('puppeteer-core');

const REPO = path.resolve(__dirname, '..', '..');
const OUT = path.join(__dirname, 'out');
fs.mkdirSync(OUT, {recursive: true});
const CHROME = process.env.CHROME ||
  '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

function loadSymbols() {
  const src = fs.readFileSync(path.join(REPO, 'src/PagesConfig.cpp'), 'utf8');
  const iconsH = fs.readFileSync(path.join(REPO, 'src/Icons.h'), 'utf8');
  const table = name => {
    const m = src.match(new RegExp(name + '\\[\\] = \\{([\\s\\S]*?)\\n\\};'));
    if (!m) throw new Error(`table ${name} not found in PagesConfig.cpp`);
    return m[1];
  };
  const names = (body, after) =>
    [...body.matchAll(new RegExp(`\\{"(\\w+)",\\s*${after}`, 'g'))].map(m => m[1]);
  const glyph = Object.fromEntries(
    [...iconsH.matchAll(/#define (ICON_\w+)\s+(\d+)/g)].map(m => [m[1], +m[2]]));
  return {
    actions: names(table('actionTable'), 'ActionKind'),
    keys: names(table('keyTable'), '&'),
    media: names(table('mediaTable'), '&'),
    mouse_buttons: names(table('mouseBtnTable'), 'MOUSE'),
    mods: names(table('modTable'), '0x'),
    icons: [...table('iconTable').matchAll(/\{"(\w+)",\s*(ICON_\w+)/g)]
      .map(m => ({name: m[1], glyph: glyph[m[2]]})),
  };
}

const symbols = loadSymbols();
let pagesDoc = JSON.parse(fs.readFileSync(path.join(REPO, 'data/pages.json'), 'utf8'));
// Fixture for the "none" action: the built-in Stream page no longer has a
// blank slot, so add a sixth user page whose slot C (6) is {"action":"none"}.
pagesDoc.user_pages.push({
  name: 'Blank', mouse_enabled: false,
  slots: JSON.parse(JSON.stringify(pagesDoc.user_pages[4].slots)).map((s, i) => i === 6 ? {action: 'none'} : s),
});
const puts = [];

function validateSlot(o) {
  const hasLabel = typeof o.label === 'string' && o.label.length > 0;
  if (hasLabel && o.label.length > 3) return ['label too long (max 3 chars)', 'label'];
  if (!symbols.actions.includes(o.action)) return [`unknown action "${o.action}"`, 'action'];
  if (!o.icon) {
    if (!hasLabel && o.action !== 'none') return ['slot needs icon or label', 'icon'];
  } else if (!symbols.icons.some(i => i.name === o.icon)) return [`unknown icon "${o.icon}"`, 'icon'];
  if (o.action === 'key') {
    if (!symbols.keys.includes(o.key)) return [`unknown key "${o.key}"`, 'key'];
    for (const m of o.mods || []) if (!symbols.mods.includes(m)) return [`unknown mod "${m}"`, 'mods'];
  }
  return null;
}
function validate(doc) {
  for (const [pi, p] of doc.user_pages.entries()) {
    if (p.slots.length !== 9) return ['page has wrong number of slots', `user_pages[${pi}]`];
    for (const [si, s] of p.slots.entries()) {
      const e = validateSlot(s);
      if (e) return [e[0], `user_pages[${pi}].slots[${si}].${e[1]}`];
    }
  }
  return null;
}

const server = http.createServer((req, res) => {
  const json = (code, obj) => { res.writeHead(code, {'Content-Type': 'application/json'}); res.end(JSON.stringify(obj)); };
  if (req.method === 'GET' && req.url === '/') {
    res.writeHead(200, {'Content-Type': 'text/html'});
    return res.end(fs.readFileSync(path.join(REPO, 'data/editor.html')));
  }
  if (req.method === 'GET' && req.url === '/api/symbols') return json(200, symbols);
  if (req.method === 'GET' && req.url === '/api/pages') return json(200, pagesDoc);
  if (req.method === 'PUT' && req.url === '/api/pages') {
    let body = '';
    req.on('data', c => body += c);
    req.on('end', () => {
      const doc = JSON.parse(body);
      puts.push(doc);
      if (body.length > 8192) return json(413, {ok: false, error: 'too large'});
      const e = validate(doc);
      if (e) return json(400, {ok: false, error: e[0], at: e[1]});
      pagesDoc = doc;
      json(200, {ok: true});
    });
    return;
  }
  json(404, {ok: false});
});

const results = [];
const check = (name, cond, detail = '') => { results.push({name, pass: !!cond, detail}); };

(async () => {
  await new Promise(r => server.listen(0, '127.0.0.1', r));
  const url = `http://127.0.0.1:${server.address().port}/`;
  const browser = await puppeteer.launch({
    executablePath: CHROME,
    headless: true,
    args: ['--no-first-run', '--no-default-browser-check'],
  });
  const page = await browser.newPage();
  const jsErrors = [];
  page.on('pageerror', e => jsErrors.push(String(e)));
  await page.setViewport({width: 900, height: 1100});
  await page.goto(url, {waitUntil: 'networkidle0'});

  const opts = sel => page.$$eval(`${sel} option`, os => os.map(o => o.value));
  const displayHidden = () => page.$eval('#f-display-row', e => getComputedStyle(e).display === 'none');
  const clickCell = i => page.$$eval('#grid .cell', (cs, i) => cs[i].click(), i);
  const save = async () => {
    const n = puts.length;
    await page.click('#save');
    for (let t = 0; t < 50 && puts.length === n; t++) await new Promise(r => setTimeout(r, 50));
    await new Promise(r => setTimeout(r, 150));
    return page.$eval('#banner', b => ({cls: b.className, text: b.textContent}));
  };
  const setAction = a => page.select('#f-action', a);

  // Check 2: dropdowns
  const actions = await opts('#f-action');
  check('action dropdown lists none', actions.includes('none'), actions.join(','));
  const icons = await opts('#f-icon');
  const NEW_ICONS = ['ban', 'camera_slr', 'media_record', 'media_stop', 'volume_off'];
  check('icon dropdown has 27 icons incl. the 5 new', icons.length === 27 && NEW_ICONS.every(i => icons.includes(i)), `${icons.length}`);
  // key dropdown appears for key actions; slot 0 on Mouse page is key ESC
  await clickCell(0);
  const keys = await opts('#f-key');
  const AZ = [...'ABCDEFGHIJKLMNOPQRSTUVWXYZ'];
  check('key dropdown lists A-Z', AZ.every(k => keys.includes(k)), `${keys.length} keys`);

  // Go to the Stream tab
  const tabNames = await page.$$eval('#tabs .tab-label', ls => ls.map(l => l.textContent));
  check('Stream tab is fifth', tabNames[4] === 'Stream', tabNames.join(','));
  await page.$$eval('#tabs .tab-label', ls => ls[4].click());
  await page.screenshot({path: path.join(OUT, 'stream-grid.png'), clip: await page.$eval('#grid', g => { const r = g.getBoundingClientRect(); return {x: r.x, y: r.y, width: r.width, height: r.height}; })});
  const svgCount = await page.$$eval('#grid .cell', cs => cs.filter(c => c.querySelector('svg')).length);
  check('all 9 Stream cells show an icon (C is the bookmark)', svgCount === 9, `${svgCount}`);
  const slotC = pagesDoc.user_pages[4].slots[6];
  check('Stream slot C is key K with GUI+ALT+SHIFT and bookmark icon',
    slotC.action === 'key' && slotC.key === 'K' && slotC.icon === 'bookmark' &&
    JSON.stringify(slotC.mods) === '["GUI","ALT","SHIFT"]', JSON.stringify(slotC));

  // Check 3a: existing none slot (fixture page "Blank", sixth tab), display row hidden, saves
  await page.$$eval('#tabs .tab-label', ls => ls[5].click());
  const cellC = await page.$$eval('#grid .cell', cs => ({svg: !!cs[6].querySelector('svg'), text: cs[6].textContent}));
  check('fixture slot C shows no icon and action "none"', !cellC.svg && /none/.test(cellC.text), JSON.stringify(cellC));
  await clickCell(6);
  check('Display row hidden for none slot', await displayHidden());
  let b = await save();
  check('save with blank none slot succeeds', /toast/.test(b.cls) && /Saved/.test(b.text), JSON.stringify(b));
  check('none slot serialised as {action:"none"}', JSON.stringify(puts.at(-1).user_pages[5].slots[6]) === '{"action":"none"}', JSON.stringify(puts.at(-1).user_pages[5].slots[6]));

  // back to the Stream page for the D-slot checks
  await page.$$eval('#tabs .tab-label', ls => ls[4].click());

  // Check 3b: switch D (key Stop) to none
  await clickCell(8);
  check('Display row visible for key slot', !(await displayHidden()));
  await setAction('none');
  check('Display row hidden after switching to none', await displayHidden());
  b = await save();
  check('save after key->none succeeds', /Saved/.test(b.text), JSON.stringify(b));
  check('key->none drops icon/key/mods', JSON.stringify(puts.at(-1).user_pages[4].slots[8]) === '{"action":"none"}', JSON.stringify(puts.at(-1).user_pages[4].slots[8]));

  // Check 3c: switch back none->key gets an icon and saves
  await setAction('key');
  check('Display row back after none->key', !(await displayHidden()));
  b = await save();
  const d = puts.at(-1).user_pages[4].slots[8];
  check('none->key gets an icon and saves', /Saved/.test(b.text) && !!d.icon, JSON.stringify(d));

  // Check 3d: regression, a key slot with neither icon nor label is still rejected
  await clickCell(5);
  await page.$eval('#f-display-row [data-mode="label"]', e => e.click());
  await page.$eval('#f-label', e => { e.value = ''; e.dispatchEvent(new Event('input')); });
  b = await save();
  check('key slot with no icon/label still rejected', /error/.test(b.cls) && /icon or label/.test(b.text), JSON.stringify(b));

  check('no JS errors on page', jsErrors.length === 0, jsErrors.join(' | '));

  // Large render of the five new icons for a visual check
  await page.evaluate(names => {
    const d = document.createElement('div');
    d.id = 'iconcheck';
    d.style.cssText = 'position:fixed;top:0;left:0;z-index:9999;background:#fff;color:#000;padding:12px;display:flex;gap:16px;font:12px sans-serif';
    for (const n of names) {
      const c = document.createElement('div');
      c.style.cssText = 'display:flex;flex-direction:column;align-items:center;gap:4px';
      c.innerHTML = `<div style="width:64px;height:64px">${ICONS[n].replace('<svg ', '<svg width="64" height="64" ')}</div><span>${n}</span>`;
      d.appendChild(c);
    }
    document.body.appendChild(d);
  }, ['volume_off', 'volume_high', 'ban', 'media_record', 'camera_slr', 'media_stop']);
  const el = await page.$('#iconcheck');
  await el.screenshot({path: path.join(OUT, 'new-icons.png')});

  await browser.close();
  server.close();
  for (const r of results) console.log(`${r.pass ? 'PASS' : 'FAIL'}  ${r.name}${r.pass ? '' : '  -> ' + r.detail}`);
  const failed = results.filter(r => !r.pass).length;
  console.log(`\n${results.length - failed}/${results.length} passed`);
  process.exit(failed ? 1 : 0);
})().catch(e => { console.error(e); server.close(); process.exit(2); });

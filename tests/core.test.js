// Checks the pure functions of src/ui.html: the code between its "core" and "page" marker lines.
// Run: node tests/core.test.js
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const assert = require('assert/strict');

const root = path.join(__dirname, '..');
const html = fs.readFileSync(path.join(root, 'src', 'ui.html'), 'utf8').replace(/\r\n/g, '\n');  // CRLF on a Windows checkout
const from = html.indexOf('// ---------- core (pure: no DOM) ----------');
const to = html.indexOf('// ---------- page ----------');
assert.ok(from > 0 && to > from, 'marker lines not found in src/ui.html');
const ctx = vm.createContext({});
vm.runInContext(html.slice(from, to), ctx);
const get = name => vm.runInContext(name, ctx);

let failed = 0, passed = 0;
function test(name, fn) {
  try {
    fn();
    passed++;
  } catch (e) {
    failed++;
    console.log(`FAIL ${name}\n  ${e.message.split('\n').join('\n  ')}`);
  }
}

const WORDS = get('WORDS'), setLanguage = get('setLanguage'), tr = get('tr'), money = get('money');
const PRIZES = get('PRIZES'), isTerm = get('isTerm'), termLabel = get('termLabel'), drawDay = get('drawDay'), claimRange = get('claimRange');
const claimState = get('claimState'), dateText = get('dateText'), daysBetween = get('daysBetween'), normalizeDraws = get('normalizeDraws');
const quickCheck = get('quickCheck'), prizeOf = get('prizeOf'), parseHistory = get('parseHistory'), historyString = get('historyString');
const addChecked = get('addChecked'), addWin = get('addWin'), setClaimed = get('setClaimed'), removeWin = get('removeWin'), clearTerm = get('clearTerm');
const termTotals = get('termTotals'), unclaimedTotal = get('unclaimedTotal'), errorText = get('errorText'), digitsOf = get('digitsOf');
const plain = v => JSON.parse(JSON.stringify(v));

// 115年 9–10月, as in tests/feed.xml.
const D = { term: 11509, special: '97606522', grand: '76160702', first: ['02096005', '28745017', '76740352'], extra: [] };

test('both languages have the same words', () => {
  assert.deepEqual(Object.keys(WORDS['zh-TW']).sort(), Object.keys(WORDS.en).sort());
  for (const id of Object.keys(PRIZES)) assert.ok(WORDS.en['p_' + id] && WORDS['zh-TW']['p_' + id], id);
});

test('every word the page uses exists', () => {
  const page = html.slice(to);
  const used = new Set([...page.matchAll(/\btr\('([A-Za-z_]+)'\s*[,)]/g)].map(m => m[1]));
  for (const m of html.matchAll(/data-t="([A-Za-z_]+)"/g)) used.add(m[1]);
  for (const k of used) assert.ok(WORDS.en[k] !== undefined, k);
});

test('every error code main.cpp sends has words', () => {
  const cpp = fs.readFileSync(path.join(root, 'src', 'main.cpp'), 'utf8');
  const codes = new Set(['parse', 'badurl']);
  for (const m of cpp.matchAll(/return "([a-z]+)[:"]/g)) codes.add(m[1]);
  for (const m of cpp.matchAll(/r\.error = "([a-z]+)"/g)) codes.add(m[1]);
  assert.ok(codes.has('timeout') && codes.has('http') && codes.has('net'), [...codes].join());
  for (const c of codes) assert.ok(WORDS.en['e_' + c] !== undefined, c);
  setLanguage('zh-TW');
  assert.equal(errorText('http:404'), '伺服器回應 404');
  assert.equal(errorText('timeout'), '連線逾時');
  assert.equal(errorText('net:12002'), '網路錯誤 12002');
  assert.equal(errorText('strange'), '網路錯誤 strange');
  setLanguage('en');
  assert.equal(errorText('parse'), 'couldn’t read the numbers');
});

test('money', () => {
  setLanguage('zh-TW');
  assert.deepEqual([200, 1000, 4000, 10000, 40000, 200000, 2000000, 10000000, 0, 1200].map(money),
    ['200 元', '1,000 元', '4,000 元', '1 萬元', '4 萬元', '20 萬元', '200 萬元', '1,000 萬元', '0 元', '1,200 元']);
  setLanguage('en');
  assert.equal(money(10000000), 'NT$10,000,000');
  assert.equal(money(200), 'NT$200');
});

test('terms and their dates', () => {
  assert.ok(isTerm(11509) && isTerm(11501) && isTerm(11511) && !isTerm(11510) && !isTerm(11513) && !isTerm(9909) && !isTerm(11509.5));
  setLanguage('zh-TW');
  assert.equal(termLabel(11509), '115年 9–10月');
  setLanguage('en');
  assert.equal(termLabel(11511), 'Nov–Dec 2026');
  assert.equal(termLabel(11501), 'Jan–Feb 2026');
  assert.equal(drawDay(11509), '2026-11-25');
  assert.equal(drawDay(11511), '2027-01-25');
  assert.equal(drawDay(11501), '2026-03-25');
  // 財政部: 115年9-10月 is claimed from 115年12月6日 to 116年3月5日.
  assert.deepEqual(plain(claimRange(11509)), { from: '2026-12-06', to: '2027-03-05' });
  assert.deepEqual(plain(claimRange(11511)), { from: '2027-02-06', to: '2027-05-05' });
  assert.deepEqual(plain(claimRange(11507)), { from: '2026-10-06', to: '2027-01-05' });
  assert.deepEqual(plain(claimRange(11501)), { from: '2026-04-06', to: '2026-07-05' });
  assert.equal(daysBetween('2026-12-31', '2027-01-01'), 1);
  assert.equal(daysBetween('2027-02-28', '2027-03-05'), 5);
  assert.equal(daysBetween('2028-02-28', '2028-03-01'), 2);
});

test('claim periods', () => {
  assert.equal(claimState(11509, '2026-11-26').state, 'before');
  assert.equal(claimState(11509, '2026-11-26').days, 10);
  assert.equal(claimState(11509, '2026-12-06').state, 'open');
  assert.equal(claimState(11509, '2026-12-17').days, 78);
  assert.equal(claimState(11509, '2027-03-05').state, 'open');
  assert.equal(claimState(11509, '2027-03-05').days, 0);
  assert.equal(claimState(11509, '2027-03-06').state, 'over');
  setLanguage('zh-TW');
  assert.equal(dateText('2027-03-05'), '116/3/5');
  setLanguage('en');
  assert.equal(dateText('2027-03-05'), 'Mar 5, 2027');
});

test('the draws from main.cpp are checked', () => {
  const list = normalizeDraws([
    { term: 11507, special: '89996565', grand: '91098182', first: ['54348835', 'x', '06595111'], extra: ['123', '12'] },
    D,
    { term: 11509, special: '00000000', grand: '76160702', first: ['02096005'], extra: [] },
    { term: 11510, special: '97606522', grand: '76160702', first: ['02096005'], extra: [] },
    { term: 11505, special: '9760652', grand: '76160702', first: ['02096005'], extra: [] },
    { term: 11503, special: '97606522', grand: '76160702', first: [], extra: [] },
    null, 'x',
  ]);
  assert.deepEqual(plain(list.map(d => d.term)), [11509, 11507]);
  assert.equal(list[0].special, '97606522');
  assert.deepEqual(plain(list[1].first), ['54348835', '06595111']);
  assert.deepEqual(plain(list[1].extra), ['123']);
  assert.deepEqual(plain(normalizeDraws(null)), []);
});

test('the last 3 digits', () => {
  assert.equal(quickCheck(D, '123').kind, 'miss');
  const six = quickCheck(D, '005');
  assert.equal(six.kind, 'need');
  assert.equal(six.sure, 200);
  assert.deepEqual(plain(six.hits), ['first']);
  const special = quickCheck(D, '522');
  assert.equal(special.kind, 'need');
  assert.equal(special.sure, 0);
  assert.deepEqual(plain(special.hits), ['special']);
  assert.deepEqual(plain(quickCheck(D, '702').hits), ['grand']);
  const extra = quickCheck(Object.assign({}, D, { extra: ['123'] }), '123');
  assert.equal(extra.sure, 200);
  assert.deepEqual(plain(extra.hits), ['extra']);
  // Every number with no prize has a 'miss' last 3, and every winner a 'need' one.
  for (let i = 0; i < 1000; i++) {
    const last3 = String(i).padStart(3, '0');
    const q = quickCheck(D, last3);
    const n = '12345' + last3;
    if (q.kind === 'miss') assert.equal(prizeOf(D, n), null, n);
    if (prizeOf(D, n)) assert.equal(q.kind, 'need', n);
  }
});

test('whole numbers', () => {
  const id = n => (prizeOf(D, n) || { id: null }).id;
  assert.equal(id('97606522'), 'special');
  assert.equal(id('76160702'), 'grand');
  assert.equal(id('02096005'), 'first');
  assert.equal(id('12096005'), 'second');
  assert.equal(id('11096005'), 'third');
  assert.equal(id('11196005'), 'fourth');
  assert.equal(id('11116005'), 'fifth');
  assert.equal(id('11111005'), 'sixth');
  assert.equal(id('11111105'), null);
  assert.equal(id('17606522'), null);   // the special prize needs all 8
  assert.equal(id('28745017'), 'first');
  assert.equal(id('99945017'), 'fourth');
  assert.equal(id('76740352'), 'first');
  assert.equal(prizeOf(D, '11111005').amount, 200);
  assert.equal(prizeOf(D, '12096005').amount, 40000);
  assert.equal(prizeOf(D, '12096005').digits, 7);
  assert.equal(prizeOf(D, '12096005').against, '02096005');
  assert.equal(prizeOf(D, '97606522').amount, 10000000);
  assert.equal(prizeOf(D, '1234567'), null);
  assert.equal(prizeOf(D, 'abcdefgh'), null);
  const X = Object.assign({}, D, { extra: ['123', '456'] });
  assert.equal(prizeOf(X, '99999456').id, 'extra');
  assert.equal(prizeOf(X, '11111005').id, 'sixth');
  // The highest prize wins when a number matches more than one First Prize number.
  const Y = Object.assign({}, D, { first: ['11111005', '22296005', '33333333'] });
  assert.equal(prizeOf(Y, '99296005').id, 'third');
});

test('the record', () => {
  const h = parseHistory('11509:12:02096005+,28745017;11507:3:;bad;11510:1:;11509:9:;11505:0:;11503:2:1234,12345678,12345678');
  assert.deepEqual(plain(h), [
    { term: 11509, checked: 12, wins: [{ n: '02096005', claimed: true }, { n: '28745017', claimed: false }] },
    { term: 11507, checked: 3, wins: [] },
    { term: 11503, checked: 2, wins: [{ n: '12345678', claimed: false }] },
  ]);
  assert.equal(historyString(h), '11509:12:02096005+,28745017;11507:3:;11503:2:12345678');
  assert.equal(historyString(parseHistory(historyString(h))), historyString(h));
  assert.deepEqual(plain(parseHistory('')), []);
  assert.deepEqual(plain(parseHistory(null)), []);

  const r = [];
  addChecked(r, 11509, 1);
  addChecked(r, 11509, 1);
  addChecked(r, 11509, -5);
  assert.equal(r[0].checked, 0);
  addChecked(r, 11509, 2);
  assert.equal(addWin(r, 11509, '11111005'), 'added');
  assert.equal(addWin(r, 11509, '11111005'), 'dup');
  assert.equal(addWin(r, 11509, '12096005'), 'added');
  setClaimed(r, 11509, '11111005', true);
  assert.equal(historyString(r), '11509:2:11111005+,12096005');
  const t = termTotals(r[0], D);
  assert.deepEqual(plain(t), { checked: 2, wins: 2, amount: 40200, open: 40000, known: true });
  assert.deepEqual(plain(termTotals(r[0], null)), { checked: 2, wins: 2, amount: 0, open: 0, known: false });
  assert.equal(unclaimedTotal(r, [D], '2026-12-17'), 40000);
  assert.equal(unclaimedTotal(r, [D], '2027-03-06'), 0);  // the claim period is over
  assert.equal(unclaimedTotal(r, [], '2026-12-17'), 0);
  removeWin(r, 11509, '12096005');
  assert.equal(historyString(r), '11509:2:11111005+');
  clearTerm(r, 11509);
  assert.equal(historyString(r), '');

  const many = [];
  for (let i = 0; i < 60; i++) addWin(many, 11509, String(10000000 + i));
  assert.equal(many[0].wins.length, 50);
  assert.equal(addWin(many, 11509, '99999999'), 'full');
  const terms = [];
  for (let t = 10001, i = 0; i < 30; i++, t = t % 100 === 11 ? (Math.floor(t / 100) + 1) * 100 + 1 : t + 2) addChecked(terms, t, 1);
  const kept = parseHistory(historyString(terms));
  assert.equal(kept.length, 24);
  assert.equal(kept[0].term, Math.max(...terms.map(e => e.term)));
  assert.ok(/^[\d:;,+]*$/.test(historyString(h)));  // what core.h's IsHistory takes
  assert.equal(parseHistory('11509:100000:').length, 0);
  assert.equal(parseHistory('11509:99999:')[0].checked, 99999);
});

test('typed and pasted numbers', () => {
  assert.equal(digitsOf('AB-1234 5678'), '12345678');
  assert.equal(digitsOf('０１２'), '012');
  assert.equal(digitsOf(undefined), '');
});

console.log(`${passed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);

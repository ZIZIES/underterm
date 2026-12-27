// predict.c and the predict.js of the browser's client get the same keys and frames, and have to show the same at every step.
//
//   node predict.mjs PREDICT-RUN PAGE/common [SECONDS] [SEED] [FOLDER WITH RECORDINGS]
import fs from 'node:fs';
import v8 from 'node:v8';
import { spawn } from 'node:child_process';
import path from 'node:path';

const [program, page, seconds = 10, first = 1, recordings] = process.argv.slice(2), dir = path.resolve(page);
const { Predict } = await import(dir + '/predict.js');
const { WORDS, WIDE, RIGHT, FG, BG, PLAIN, FAINT, BOLD, REVERSE, ITALIC, UNDERLINE } = await import(dir + '/thin.js');

let seed = Number(first);
const rnd = (n) => (seed = seed * 48271 % 2147483647) % n, pick = (a) => a[rnd(a.length)];
const cols = 40, rows = 3;
const LOOKS = [[BOLD, 1], [FAINT, 2], [ITALIC, 3], [UNDERLINE, 4], [REVERSE, 7]];
const cell = (c, o) => [c[o] || (c[o + 1] & RIGHT ? 0 : 32), LOOKS.reduce((n, [m, b]) => n | (c[o + 1] & m ? 1 << b : 0), 0),
	c[o + 2] === FG ? 0xffffffff : c[o + 2]].map((n) => n.toString(16)).join(':') + ':' + (c[o + 1] & RIGHT ? 2 : c[o + 1] & WIDE ? 1 : 0);
const row = (c, o) => { const r = []; for (let x = 0; x < cols; x++) r.push(cell(c, o + x * WORDS)); return r.join(' '); };

const pool = [];
if (recordings)
	for (const f of fs.readdirSync(recordings))
		for (const s of v8.deserialize(fs.readFileSync(`${recordings}/${f}`)).states)
			for (let i = 0; i < 1; i++) {
				const W = s.cells.length / 24, cells = s.cells.slice(s.y * W, s.y * W + cols * WORDS);
				if (s.x < cols)
					pool.push({ cells, x: s.x, visible: s.visible });
			}
const texts = ['$ ', '> ', 'password: ', '$ ls -l', '~/漢字 $ ', '', '$ echo xx', 'read> ***', '$ a          12:00'];
const screen = (g) => { // another picture
	if (pool.length && rnd(2)) {
		const s = pick(pool);
		g.cursor.y = rnd(rows);
		g.cells.set(s.cells, g.at[g.cursor.y]);
		Object.assign(g.cursor, { x: s.x, visible: s.visible });
		return;
	}
	const y = g.cursor.y = rnd(rows), t = pick(texts);
	let x = 0;
	for (let i = 0; i < cols; i++)
		g.cells.set([32, 0, FG, BG, PLAIN], g.at[y] + i * WORDS);
	for (const c of t) {
		const wide = c > '\u2000', o = g.at[y] + x * WORDS;
		g.cells.set([c.codePointAt(0), wide ? WIDE : 0, rnd(9) ? FG : pick([1, 8, 240, 0x1808080]), BG, PLAIN], o);
		if (wide)
			g.cells.set([0, RIGHT, FG, BG, PLAIN], o + WORDS);
		x += wide ? 2 : 1;
	}
	g.cursor.x = rnd(4) ? t.includes('12') ? 3 : x : rnd(x + 1);
	if (g.cells[g.at[y] + g.cursor.x * WORDS + 1] & RIGHT)
		g.cursor.x--;
	g.cursor.visible = rnd(30) > 0;
};
// (characters whose width terminals do not agree on are not guessed in a terminal: none of them here)
const keys = ['a', 'b', ' ', '*', '漢', '\x7f', '\x1b[D', '\x1b[C', '\r', '\x1b[A', '\x03', 'é', 'xyz', '\x1b[D\x1b[D', '\u0301', '\t', '\x1bOD', '\x1bOC', 'q\x7f', null];

const c = spawn(program, { stdio: ['pipe', 'pipe', 'inherit'] });
let failed = false, steps = 0, ahead = 0;
c.on('close', (code) => { if (code) { console.log('the program ended with', code); process.exit(1); } });
const begun = performance.now();
let clock = 0, timer = null;
const p = new Predict({ now: () => clock, later: (f, ms) => timer = { at: clock + ms, f }, cancel: (t) => { if (t === timer) timer = null; } });
let rest = '', got = [], enough = null;
c.stdout.on('data', (data) => {
	const l = (rest + data).split('\n');
	rest = l.pop();
	for (const s of l)
		got.push(s);
	enough?.();
});
while (performance.now() - begun < seconds * 1000 && !failed) {
	const said = [], wants = [], what = [];
	for (let round = 0; round < 100; round++) {
		const g = { cols, rows, cells: new Uint32Array(cols * rows * WORDS), at: Uint32Array.from({ length: rows }, (_, y) => y * cols * WORDS), dirty: new Uint8Array(rows), cursor: { x: 0, y: 0, visible: true } };
		for (let i = 0; i < g.cells.length; i += WORDS)
			g.cells.set([32, 0, FG, BG, PLAIN], i);
		let serial = 0, settled = 0, written = 0, sent = '';
		const see = () => {
			const s = `S ${g.cursor.y} ${g.cursor.x} ${g.cursor.visible ? 1 : 0} ${cols} ${row(g.cells, g.at[g.cursor.y])}`;
			if (s !== sent)
				said.push(sent = s);
		};
		const asks = (l) => {
			said.push(l);
			const s = p.shown, late = p.log.length && clock - p.log[0].at >= 250 + p.rtt ? 1 : 0;
			wants.push(`${s ? `${s.y} ${s.x} ${late} ${row(s.cells, 0)}` : '-'} ${timer ? Math.round(timer.at) : 0}`);
			what.push(said.length);
			steps++;
			ahead += s ? 1 : 0;
		};
		const run = (to) => {
			while (timer && timer.at <= to) {
				const t = timer;
				timer = null;
				clock = t.at;
				t.f();
				asks(`K ${clock}`);
			}
			clock = to;
		};
		p.forget();
		p.flags = 0;
		said.push('N');
		see();
		const rtt = rnd(6) ? 20 + rnd(400) : rnd(20);
		p.measured(rtt);
		asks(`L ${rtt} 0`);
		for (let i = 0; i < 60; i++) {
			run(clock + rnd(120));
			if (rnd(5) > 1) {
				const k = rnd(4) ? pick(['a', 'b', 'l', ' ']) : pick(keys);
				if (k === null)
					p.other(++serial, g);
				else
					p.typed(++serial, k, g);
				asks(`T ${clock} ${serial} ${k === null ? '-' : Buffer.from(k).toString('hex')}`);
				continue;
			}
			const can = p.log.filter((e) => e.state), e = can.length && rnd(5) ? pick(can) : null;
			if (e) { // answered as guessed
				g.cells.set(e.state.cells, g.at[e.state.y]);
				Object.assign(g.cursor, { x: e.state.x, y: e.state.y, visible: true });
				written = Math.max(written, e.serial);
			} else {
				written += rnd(serial - written + 1);
				if (rnd(3) === 0)
					screen(g);
			}
			settled = Math.min(written, settled + rnd(4));
			see();
			const secret = rnd(20) ? 0 : 4;
			p.frame({ written, settled, flags: secret }, g);
			asks(`F ${clock} ${written} ${settled} ${secret}`);
		}
		run(clock + 2000);
	}
	got = [];
	c.stdin.write(said.join('\n') + '\n');
	while (got.length < wants.length)
		await new Promise((done) => enough = done);
	for (let i = 0; i < wants.length; i++) {
		if (wants[i] === got[i])
			continue;
		console.log(`other than in the browser, at step ${i} (seed ${first}):`);
		const brief = (l) => l.replace(/ 20:0:ffffffff:0/g, ' _').replace(/:0:ffffffff:0/g, '').replace(/( _)+$/, '');
		const from = Math.max(what[i] - 14, 0);
		console.log('  ', said.slice(0, what[i]).findLast((l) => l[0] === 'L'));
		for (let n = from; n < what[i]; n++) {
			console.log('  ', brief(said[n]));
			const at = what.indexOf(n + 1);
			if (at >= 0 && at < i)
				console.log('      ->', brief(got[at]));
		}
		console.log('page  ', brief(wants[i]));
		console.log('here  ', brief(got[i]));
		failed = true;
		break;
	}
}
c.stdin.end();
console.log(`${failed ? 'DIFFERENT' : 'the same'}: ${steps} steps, something typed was shown early in ${ahead}`);
process.exitCode = failed ? 1 : 0;

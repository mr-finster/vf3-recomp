// Every lobby test file, one after another, each to its end even if one fails; at the end, every failed check by file,
// what it got and what it wanted (each test prints its own "FAIL what: got (wanted ...)"), so a failure that happens
// once in a while, here or in CI, says exactly which.   node test/all.mjs src/index.js   (npm test runs it)
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';
const lobby = process.argv[2] || 'src/index.js';
const files = ['pairing.test.mjs', 'watch.test.mjs', 'ws-over.test.mjs', 'switches.test.mjs', 'pairing-switched.mjs', 'review.test.mjs', 'counts.test.mjs', 'score.test.mjs'];
files.push('room2.test.mjs');   // (Rooms 2, /v2/room/*: its truth table and rotation)
files.push('room2-review.test.mjs');   // (Rooms 2: the review's findings before it went live, a test each)
files.push('room2-beta2.test.mjs');   // (Rooms beta2: the room's rules, the name filter's HEADS)
files.push('room2-pair.test.mjs');   // (6h: the same two whose session never starts, not seated together again and again)
files.push('room2-far.test.mjs');   // (Max ping, the room's rule: a pair over it not played, not seated again; the list's row)
const quiet = process.argv.includes('--quiet');   // (only the failures and the summary)
const failed = [];
files.push('snap.test.mjs');
files.push('room2-count.test.mjs');   // (a Rooms 2 room's head count on the list: members and max, "2/6" on the online page)
files.push('random-apart.test.mjs');   // (Random: two too far for a ping limit, apart a minute, not ten)
files.push('vf4.test.mjs');   // (VF4 Recomp's five sets: each meets only its own, counted under its own key)   // (watching's snapshots: their own line, so the list above can grow apart)
for (const f of files) {
	const code = await new Promise((done) => {
		const p = spawn(process.execPath, [fileURLToPath(new URL('./' + f, import.meta.url)), lobby], { stdio: ['ignore', 'pipe', 'pipe'] });
		let out = '';
		p.stdout.on('data', (d) => { out += d; if (!quiet) process.stdout.write(d); });
		p.stderr.on('data', (d) => { out += d; });
		p.on('close', (c) => {
			const lines = out.split('\n');
			for (const l of lines) if (/^\s*FAIL /.test(l)) failed.push(f + ': ' + l.trim());
			if (c !== 0 && !lines.some((l) => /^\s*FAIL /.test(l))) failed.push(f + ': exited ' + c + ' with no FAIL line: ' + lines.filter((l) => l.trim()).slice(-5).join(' | '));
			done(c);
		});
	});
	if (quiet && code === 0) console.log('ok   ' + f);
}
if (failed.length) { console.log('\n' + failed.length + ' FAILED:'); for (const l of failed) console.log('  ' + l); }
else console.log('\nall passed (' + files.join(', ') + ')');
process.exit(failed.length ? 1 : 0);

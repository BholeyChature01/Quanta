// Stands in for quanta-engine live: prints hello + state, echoes each stdin line as an event,
// exits on {"cmd":"quit"} or {"cmd":"crash"} (code 3). Writes in odd chunks on purpose.
import readline from 'node:readline';

const out = (o) => process.stdout.write(JSON.stringify(o) + '\n');
out({ type: 'hello', t_ms: 0, protocol: 1, has_gpu: false });
out({ type: 'state', t_ms: 1, running: false, policy: null, hog: false, elapsed_s: 0 });
const rl = readline.createInterface({ input: process.stdin });
rl.on('line', (line) => {
  const cmd = JSON.parse(line);
  if (cmd.cmd === 'quit') process.exit(0);
  if (cmd.cmd === 'crash') process.exit(3);
  const s = JSON.stringify({ type: 'echo', t_ms: 2, cmd }) + '\n';
  process.stdout.write(s.slice(0, 5));
  setTimeout(() => process.stdout.write(s.slice(5)), 5);
});
rl.on('close', () => process.exit(0));

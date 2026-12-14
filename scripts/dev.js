// npm run dev: engine + relay (CLI, port 7878) and the Vite dev server (5173) together.
import { spawn } from 'node:child_process';

const kids = [
  spawn(process.execPath, ['cli/bin/quanta.js', 'start', '--no-open', '--dev-origin', 'http://localhost:5173'], { stdio: 'inherit' }),
  spawn('npm', ['run', 'dev', '-w', 'dashboard'], { stdio: 'inherit', shell: true }),
];
const stop = () => kids.forEach((k) => k.kill());
process.on('SIGINT', stop);
kids.forEach((k) => k.on('exit', stop));

import react from '@vitejs/plugin-react';
import { defineConfig } from 'vite';

// Dev: the CLI runs on 7878 (engine + relay); Vite proxies the WebSocket to it.
export default defineConfig({
  plugins: [react()],
  server: { port: 5173, strictPort: true, proxy: { '/ws': { target: 'ws://127.0.0.1:7878', ws: true } } },
  build: { outDir: '../cli/dashboard-dist', emptyOutDir: true },
});

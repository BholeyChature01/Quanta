import os from 'node:os';

/** Addresses a robot on the LAN can use to reach this laptop's engine (loopback last). */
export function robotUrls(port, interfaces = os.networkInterfaces()) {
  const urls = [];
  for (const list of Object.values(interfaces)) {
    for (const a of list ?? []) {
      const v4 = a.family === 'IPv4' || a.family === 4;
      if (v4 && !a.internal) urls.push(`ws://${a.address}:${port}/`);
    }
  }
  urls.push(`ws://127.0.0.1:${port}/`);
  return urls;
}

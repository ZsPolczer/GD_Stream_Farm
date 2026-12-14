// Sends fake events to a running bridge started with ALLOW_SIMULATE=1.
const base = process.env.BRIDGE_URL ?? 'http://127.0.0.1:38473';

async function send(payload) {
  const res = await fetch(`${base}/simulate`, {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(payload),
  });
  const text = await res.text();
  console.log(res.status, payload.type, text);
}

await send({ type: 'follow', user: 'tester' });
await send({ type: 'gift', gift: 'Rose', user: 'tester' });
await new Promise((resolve) => setTimeout(resolve, 300));
await send({ type: 'gift', gift: 'Galaxy', user: 'tester' });
await new Promise((resolve) => setTimeout(resolve, 300));
await send({ type: 'chat', user: 'tester', comment: '!Bloodbath' });

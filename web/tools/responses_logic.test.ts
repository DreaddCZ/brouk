import { test } from 'node:test';
import assert from 'node:assert/strict';
import { exportNotice, missingBodies, toPostman, type RequestDetails } from './requests_logic.js';
import {
  bodyFromProtocol, hideInText, isSecretName, kMaxBodyChars, knownSecrets, mayHaveBody, structureOf, toExample,
  type LoadedBody, type ResponseMode,
} from './responses_logic.js';

const kJwt = 'eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxIn0.c2ln';

function example(text: string, mode: ResponseMode, type = 'application/json', secrets: string[] = []): Record<string, unknown> {
  return toExample({ status: 200, responseHeaders: [['Content-Type', type]] }, { kind: 'text', text }, {}, mode,
    new Set(['authorization', 'cookie']), secrets);
}

test('bodies from the protocol', () => {
  assert.deepEqual(bodyFromProtocol({ body: 'x', base64Encoded: false }), { kind: 'text', text: 'x' });
  assert.deepEqual(bodyFromProtocol({ body: '' }), { kind: 'empty' });
  assert.equal(bodyFromProtocol({ body: 'AAAA', base64Encoded: true }).kind, 'omitted');
  assert.equal(bodyFromProtocol({ body: 'x'.repeat(kMaxBodyChars + 1) }).kind, 'omitted');
  assert.equal(bodyFromProtocol({}).kind, 'omitted');
  assert.equal(mayHaveBody('GET', 200), true);
  assert.equal(mayHaveBody('GET', 404), true);
  for (const status of [0, 204, 302, 304]) assert.equal(mayHaveBody('GET', status), false);
  assert.equal(mayHaveBody('HEAD', 200), false);
});

test('secret names', () => {
  for (const name of ['access_token', 'refreshToken', 'password', 'client-secret', 'X-Api-Key', 'sid', 'userPwd']) {
    assert.equal(isSecretName(name), true, name);
  }
  for (const name of ['id', 'name', 'tokens_used', 'side', 'shipping', 'author']) assert.equal(isSecretName(name), false, name);
});

test('structure has no values', () => {
  assert.deepEqual(
    structureOf({ id: 7, name: 'Ann', ok: false, none: null, tags: ['a', 'b'], rows: [{ a: 1 }, { a: 2 }, { a: 1, b: 'x' }],
      byUser: { 'ann@example.com': 1, 'bob@example.com': 2 }, empty: [] }),
    { id: 0, name: 'string', ok: true, none: null, tags: ['string'], rows: [{ a: 0 }, { a: 0, b: 'string' }],
      byUser: { '{key}': 0 }, empty: [] });
  assert.equal(JSON.stringify(structureOf(JSON.parse('{"__proto__":{"a":"x"}}'))), '{"__proto__":{"a":"string"}}');
  const text = example('<p>Ann</p>', 'structure', 'text/html');
  assert.equal(text['body'], '');
  assert.equal(text['name'], '200 OK (body left out: not JSON)');
});

test('full JSON keeps values and hides secrets', () => {
  const body = example(JSON.stringify({
    name: 'Ann', access_token: 'abc', note: `got ${kJwt}`, password: { value: 'p', length: 8, expired: true },
    echoed: 'x sent-secret y', next: 'https://a.example/?page=2&api_key=k1',
  }), 'full', 'application/json', ['sent-secret'])['body'] as string;
  assert.deepEqual(JSON.parse(body), {
    name: 'Ann', access_token: '<hidden>', note: 'got <hidden>',
    password: { value: '<hidden>', length: 0, expired: true },
    echoed: 'x <hidden> y', next: 'https://a.example/?page=2&api_key=<hidden>',
  });
});

test('large numbers keep their digits', () => {
  assert.equal(example('{"id":12345678901234567890}', 'full')['body'], '{\n  "id": 12345678901234567890\n}');
  assert.equal(example('{"id":12345678901234567890}', 'structure')['body'], '{\n  "id": 0\n}');
  assert.equal(example('{"pin":12345678901234567890}', 'full')['body'], '{\n  "pin": 0\n}');
});

test('text bodies hide secrets', () => {
  assert.equal(hideInText('<a><Password x="1">p</Password><b>q</b></a>', []), '<a><Password x="1"><hidden></Password><b>q</b></a>');
  assert.equal(hideInText('var s = {"apiKey": "k\\"1", "a": "b"};', []), 'var s = {"apiKey": "<hidden>", "a": "b"};');
  assert.equal(hideInText('Authorization: Bearer abcdefgh123', []), 'Authorization: Bearer <hidden>');
});

test('hostile bodies are handled quickly and never pass unchecked', () => {
  const start = performance.now();
  for (const part of ['eyJ', 'a.', '<a', '"a":"', '\\"', '<a ', 'Bearer ', '=']) {
    hideInText(part.repeat(Math.floor(kMaxBodyChars / part.length)), []);
  }
  assert.ok(performance.now() - start < 5000);
  const deep = example('['.repeat(100_000) + ']'.repeat(100_000), 'full');
  assert.equal(deep['body'], '');
  assert.ok(/body left out/.test(String(deep['name'])));
});

test('secrets sent with requests', () => {
  assert.deepEqual(
    knownSecrets([['Authorization', 'Bearer opaque-token'], ['Cookie', 'sid=session-value; a=1'], ['Accept', 'text/html-long']],
      new Set(['authorization', 'cookie'])),
    ['sid=session-value; a=1', 'Bearer opaque-token', 'session-value', 'opaque-token']);
});

test('response headers', () => {
  const headers = [[':status', '200'], ['Content-Type', 'application/json'], ['Content-Encoding', 'gzip'],
    ['Set-Cookie', 'sid=abc; Path=/\nb=c'], ['X-Auth-Token', 't'], ['X-User', 'Ann']] as const;
  const of = (mode: ResponseMode): unknown => toExample({ status: 200, responseHeaders: headers }, { kind: 'empty' }, {}, mode,
    new Set(), [])['header'];
  assert.deepEqual(of('full'), [
    { key: 'Content-Type', value: 'application/json' }, { key: 'Set-Cookie', value: 'sid=<hidden>; Path=/' },
    { key: 'Set-Cookie', value: 'b=<hidden>' }, { key: 'X-Auth-Token', value: '<hidden>' }, { key: 'X-User', value: 'Ann' },
  ]);
  assert.deepEqual(of('structure'), [
    { key: 'Content-Type', value: 'application/json' }, { key: 'Set-Cookie', value: 'string' },
    { key: 'X-Auth-Token', value: 'string' }, { key: 'X-User', value: 'string' },
  ]);
});

test('Postman export with responses', () => {
  const request = (seq: number, status: number): RequestDetails => ({
    seq, id: String(seq), url: `https://api.example.com/${seq}`, method: 'GET', type: 'Fetch', status,
    mimeType: 'application/json', finished: true, error: '', started: 0, duration: 0, size: 1,
    requestHeaders: [['Authorization', `Bearer opaque-token-${seq}`]], responseHeaders: [['Content-Type', 'application/json']],
  });
  const requests = [request(1, 200), request(2, 404), request(3, 0)];
  const bodies = new Map<number, LoadedBody>([
    [1, { kind: 'text', text: '{"echo":"opaque-token-2"}' }], [2, { kind: 'omitted', reason: 'not available' }]]);
  const items = (mode: ResponseMode): Record<string, unknown>[] => {
    const { collection } = toPostman(requests, 'x', ['authorization'], { mode, bodies });
    assert.ok(!JSON.stringify(collection).includes('opaque-token'));
    assert.equal(missingBodies(collection), mode === 'none' ? 0 : 1);
    return (collection['item'] as { item: Record<string, unknown>[] }[])[0]?.item ?? [];
  };
  assert.ok(items('none').every((item) => !('response' in item)));
  const [first, second, third] = items('full');
  const response = (first?.['response'] as Record<string, unknown>[])[0];
  assert.equal(response?.['code'], 200);
  assert.equal(response?.['status'], 'OK');
  assert.deepEqual(response?.['originalRequest'], first?.['request']);
  assert.equal(response?.['body'], '{\n  "echo": "<hidden>"\n}');
  assert.equal((second?.['response'] as Record<string, unknown>[])[0]?.['name'], '404 Not Found (body left out: not available)');
  assert.ok(third !== undefined && !('response' in third));
});

test('notice after the export', () => {
  assert.equal(exportNotice(2, 'none', false, 0), 'Exported 2 requests. The collection contains no secret values.');
  const full = exportNotice(1, 'full', false, 1);
  assert.ok(/personal data/.test(full));
  assert.ok(/1 response body was left out/.test(full));
  assert.ok(!/no secret values/.test(full));
});

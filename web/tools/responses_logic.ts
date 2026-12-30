/**
 * Responses in the Postman export (006): what of a recorded response goes
 * into the collection, with secrets hidden. Kept free of the DOM.
 */

export type ResponseMode = 'none' | 'structure' | 'full';

/** A response body as loaded for the export. */
export type LoadedBody =
  | { readonly kind: 'text'; readonly text: string }
  | { readonly kind: 'empty' }
  | { readonly kind: 'omitted'; readonly reason: string };

type HeaderPair = readonly [string, string];

/** Larger bodies are left out: shortened JSON would not be valid. */
export const kMaxBodyChars = 256 * 1024;
/** All bodies of one export together. */
export const kMaxTotalBodyChars = 8 * 1024 * 1024;

export const kHidden = '<hidden>';

const kStatusTexts: Readonly<Record<number, string>> = {
  200: 'OK', 201: 'Created', 202: 'Accepted', 204: 'No Content', 206: 'Partial Content', 301: 'Moved Permanently',
  302: 'Found', 303: 'See Other', 304: 'Not Modified', 307: 'Temporary Redirect', 308: 'Permanent Redirect',
  400: 'Bad Request', 401: 'Unauthorized', 403: 'Forbidden', 404: 'Not Found', 405: 'Method Not Allowed',
  406: 'Not Acceptable', 408: 'Request Timeout', 409: 'Conflict', 410: 'Gone', 412: 'Precondition Failed',
  413: 'Content Too Large', 415: 'Unsupported Media Type', 422: 'Unprocessable Content', 429: 'Too Many Requests',
  500: 'Internal Server Error', 501: 'Not Implemented', 502: 'Bad Gateway', 503: 'Service Unavailable',
  504: 'Gateway Timeout',
};

export function statusText(status: number): string {
  return kStatusTexts[status] ?? '';
}

/**
 * False for responses that have no body. A redirect shares its protocol id
 * with the request it led to, so asking would return the wrong body.
 */
export function mayHaveBody(method: string, status: number): boolean {
  return method !== 'HEAD' && status >= 200 && status !== 204 && status !== 205 && Math.floor(status / 100) !== 3;
}

/** The answer of Network.getResponseBody as a body for the export. */
export function bodyFromProtocol(result: Readonly<Record<string, unknown>>): LoadedBody {
  const body = result['body'];
  if (typeof body !== 'string') return { kind: 'omitted', reason: 'not available' };
  if (body === '') return { kind: 'empty' };
  if (result['base64Encoded'] === true) return { kind: 'omitted', reason: 'binary' };
  if (body.length > kMaxBodyChars) return { kind: 'omitted', reason: 'over 256 kB' };
  return { kind: 'text', text: body };
}

/** True for names of JSON fields, parameters and elements that hold secrets. */
export function isSecretName(name: string): boolean {
  const plain = name.toLowerCase().replace(/[^a-z0-9]/g, '');
  return /password|passwd|passphrase|secret|apikey|privatekey|accesskey|credential|authorization|signature|sessionid/
    .test(plain) || /(token|pwd|jwt|cookie)$/.test(plain) || ['sid', 'sig', 'otp', 'pin'].includes(plain);
}

/**
 * Secret values sent in the requests, to be hidden where a response repeats
 * them: whole header values, without their scheme ("Bearer"), and single
 * cookies. Short ones are skipped, as they would match ordinary text.
 */
export function knownSecrets(headers: readonly HeaderPair[], secretHeaders: ReadonlySet<string>): string[] {
  const found = new Set<string>();
  for (const [name, value] of headers) {
    const lower = name.toLowerCase();
    if (!secretHeaders.has(lower)) continue;
    found.add(value).add(value.replace(/^[A-Za-z]+ +/, ''));
    if (lower === 'cookie') {
      for (const part of value.split(';')) found.add(part.slice(part.indexOf('=') + 1).trim());
    }
  }
  return [...found].filter((value) => value.length >= 8).sort((a, b) => b.length - a.length);
}

/** Hides secrets in text that is not (or is inside) JSON. */
export function hideInText(text: string, secrets: readonly string[]): string {
  let result = text;
  for (const secret of secrets) result = result.replaceAll(secret, kHidden);
  // The patterns start only at the start of a word, so that long text from
  // a page cannot make them slow.
  return result
    .replace(/(?<![\w-])eyJ[\w-]*(?:\.[\w-]*){2,4}/g, kHidden)
    .replace(/(?<!\w)(Bearer +)[\w.~+/=-]{8,}/gi, `$1${kHidden}`)
    .replace(/(?<![\w.-])([\w.-]+)=([^&\s"'<>#;]+)/g,
      (all: string, name: string) => (isSecretName(name) ? `${name}=${kHidden}` : all))
    .replace(/"([\w.-]+)"(\s*:\s*)"(?:[^"\\]|\\.)*"/g,
      (all: string, name: string, colon: string) => (isSecretName(name) ? `"${name}"${colon}"${kHidden}"` : all))
    .replace(/<([\w:.-]+)(\s[^<>]*)?>[^<]+(?=<)/g,
      (all: string, name: string, attributes: string | undefined) =>
        (isSecretName(name) ? `<${name}${attributes ?? ''}>${kHidden}` : all));
}

function isObject(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

/** A copy with secrets hidden; `secret` when a parent has a secret name. */
function hideInJson(value: unknown, secrets: readonly string[], secret: boolean): unknown {
  if (typeof value === 'string') return secret && value !== '' ? kHidden : hideInText(value, secrets);
  if (typeof value === 'number') return secret ? 0 : value;
  if (Array.isArray(value)) return (value as unknown[]).map((item) => hideInJson(item, secrets, secret));
  // Object.fromEntries also keeps a "__proto__" member as plain data.
  if (isObject(value) && !isRawNumber(value)) {
    return Object.fromEntries(Object.entries(value).map(([key, item]) =>
      [hideInText(key, secrets), hideInJson(item, secrets, secret || isSecretName(key))]));
  }
  return secret && isRawNumber(value) ? 0 : value;
}

/** Object keys that are data (an id, an email address), not a field name. */
function isDataKey(key: string): boolean {
  return key.includes('@') || /^\d+$/.test(key) || /^[0-9a-f]{8}-[0-9a-f]{4}-/i.test(key) || key.length > 64;
}

/**
 * The shape of a JSON value: every value replaced by a placeholder of its
 * type. A list keeps one item of each different shape.
 */
export function structureOf(value: unknown): unknown {
  if (typeof value === 'string') return 'string';
  if (typeof value === 'number') return 0;
  if (typeof value === 'boolean') return true;
  if (Array.isArray(value)) {
    const shapes = new Map<string, unknown>();
    for (const item of value as unknown[]) {
      const shape = structureOf(item);
      shapes.set(JSON.stringify(shape), shape);
    }
    return [...shapes.values()];
  }
  if (isObject(value)) {
    return Object.fromEntries(Object.entries(value).map(([key, item]) =>
      [isDataKey(key) ? '{key}' : key, structureOf(item)]));
  }
  return null;
}

// Numbers too large for JavaScript (64-bit ids) keep their digits through
// JSON.rawJSON, which Chromium has but TypeScript's ES2022 library does not.
interface RawJson {
  rawJSON?: (text: string) => unknown;
  isRawJSON?: (value: unknown) => boolean;
}
const rawJson = JSON as unknown as RawJson;

function isRawNumber(value: unknown): boolean {
  return rawJson.isRawJSON?.(value) === true;
}

function parseKeepingNumbers(text: string): unknown {
  const revive = (_key: string, value: unknown, context?: { source?: string }): unknown =>
    typeof value === 'number' && !Number.isSafeInteger(value) && context?.source !== undefined && rawJson.rawJSON
      ? rawJson.rawJSON(context.source) : value;
  return JSON.parse(text, revive) as unknown;
}

/** A body ready for the collection. */
function exportedBody(body: LoadedBody, mode: ResponseMode, secrets: readonly string[]): LoadedBody {
  if (body.kind !== 'text') return body;
  try {
    const data = mode === 'structure' ? JSON.parse(body.text) as unknown : parseKeepingNumbers(body.text);
    const result = mode === 'structure' ? structureOf(data) : hideInJson(data, secrets, false);
    return { kind: 'text', text: JSON.stringify(result, null, 2) };
  } catch (error) {
    // Anything but a syntax error is JSON nested too deeply to go through:
    // better no body than one not fully checked.
    if (!(error instanceof SyntaxError)) return { kind: 'omitted', reason: 'nested too deeply' };
    return mode === 'structure' ? { kind: 'omitted', reason: 'not JSON' }
      : { kind: 'text', text: hideInText(body.text, secrets) };
  }
}

function exportedHeaders(
  headers: readonly HeaderPair[], mode: ResponseMode, secretHeaders: ReadonlySet<string>, secrets: readonly string[],
): { key: string; value: string }[] {
  // They describe the body as it was sent, not the decoded one exported.
  const skipped = ['content-length', 'content-encoding', 'transfer-encoding'];
  return headers.filter(([name]) => !name.startsWith(':') && !skipped.includes(name.toLowerCase()))
    .flatMap(([key, value]) => {
      const name = key.toLowerCase();
      if (name === 'content-type') return [{ key, value }];
      if (mode === 'structure') return [{ key, value: 'string' }];
      if (name === 'set-cookie') {
        // The protocol joins several cookies with line breaks.
        return value.split('\n').map((cookie) => ({ key, value: cookie.replace(/^([^=;]*)=[^;]*/, `$1=${kHidden}`) }));
      }
      return [{ key, value: secretHeaders.has(name) || isSecretName(name) ? kHidden : hideInText(value, secrets) }];
    });
}

export interface ResponseSource {
  readonly status: number;
  readonly responseHeaders: readonly HeaderPair[];
}

/**
 * The response as an example of a Postman Collection v2.1 item. A body that
 * is left out is explained in the example's name.
 */
export function toExample(
  response: ResponseSource, body: LoadedBody, originalRequest: unknown, mode: ResponseMode,
  secretHeaders: ReadonlySet<string>, secrets: readonly string[],
): Record<string, unknown> {
  const result = exportedBody(body, mode, secrets);
  const type = response.responseHeaders.find(([name]) => name.toLowerCase() === 'content-type')?.[1].toLowerCase() ?? '';
  const language = type.includes('json') ? 'json' : type.includes('html') ? 'html' : type.includes('xml') ? 'xml' : 'text';
  const title = `${response.status} ${statusText(response.status)}`.trim();
  return {
    name: result.kind === 'omitted' ? `${title} (body left out: ${result.reason})` : title,
    originalRequest,
    status: statusText(response.status),
    code: response.status,
    _postman_previewlanguage: language,
    header: exportedHeaders(response.responseHeaders, mode, secretHeaders, secrets),
    cookie: [],
    body: result.kind === 'text' ? result.text : '',
  };
}

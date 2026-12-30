/** Requests tool (006): filtering and Postman export, kept free of the DOM. */
import { isRecord } from '../shared/bridge.js';
import {
  hideInText, isSecretName, knownSecrets, requestBodyWithVariables, toExample, type LoadedBody, type Replace,
  type ResponseMode,
} from './responses_logic.js';

export interface RequestSummary {
  readonly seq: number;
  readonly id: string;
  readonly url: string;
  readonly method: string;
  readonly type: string;
  readonly status: number;
  readonly mimeType: string;
  readonly finished: boolean;
  readonly error: string;
  readonly started: number;
  readonly duration: number;
  readonly size: number;
}

export interface RequestDetails extends RequestSummary {
  readonly requestHeaders: readonly (readonly [string, string])[];
  readonly responseHeaders: readonly (readonly [string, string])[];
  readonly postData?: string;
  readonly postDataTruncated?: boolean;
}

export function parseSummary(value: unknown): RequestSummary | null {
  if (!isRecord(value)) return null;
  const s = (k: string): string => (typeof value[k] === 'string' ? value[k] : '');
  const n = (k: string): number => (typeof value[k] === 'number' ? value[k] : 0);
  if (typeof value['seq'] !== 'number' || typeof value['url'] !== 'string') return null;
  return {
    seq: n('seq'), id: s('id'), url: s('url'), method: s('method'), type: s('type'), status: n('status'),
    mimeType: s('mimeType'), finished: value['finished'] === true, error: s('error'), started: n('started'),
    duration: typeof value['duration'] === 'number' ? value['duration'] : -1,
    size: typeof value['size'] === 'number' ? value['size'] : -1,
  };
}

function headerList(value: unknown): [string, string][] {
  if (!Array.isArray(value)) return [];
  const list: unknown[] = value;
  return list.flatMap((pair) =>
    Array.isArray(pair) && typeof pair[0] === 'string' && typeof pair[1] === 'string'
      ? [[pair[0], pair[1]] as [string, string]] : []);
}

export function parseDetails(value: unknown): RequestDetails | null {
  const summary = parseSummary(value);
  if (summary === null || !isRecord(value)) return null;
  const details: RequestDetails = {
    ...summary,
    requestHeaders: headerList(value['requestHeaders']),
    responseHeaders: headerList(value['responseHeaders']),
    ...(typeof value['postData'] === 'string' ? { postData: value['postData'] } : {}),
    ...(value['postDataTruncated'] === true ? { postDataTruncated: true } : {}),
  };
  return details;
}

export type TypeFilter = 'fetch' | 'all' | 'document' | 'script' | 'stylesheet' | 'image' | 'other';
export type StatusFilter = 'all' | '2xx' | '3xx' | '4xx' | '5xx' | 'failed';

export interface Filters {
  readonly type: TypeFilter;
  readonly method: string;  // '' for all
  readonly status: StatusFilter;
  readonly text: string;
}

const kTypes: Record<string, TypeFilter> = {
  Fetch: 'fetch', XHR: 'fetch', Document: 'document', Script: 'script', Stylesheet: 'stylesheet', Image: 'image',
};

export function matchesFilters(request: RequestSummary, filters: Filters): boolean {
  if (filters.type !== 'all' && (kTypes[request.type] ?? 'other') !== filters.type) return false;
  if (filters.method !== '' && request.method !== filters.method) return false;
  switch (filters.status) {
    case 'failed':
      if (request.error === '' && request.status < 400) return false;
      break;
    case 'all':
      break;
    default:
      if (Math.floor(request.status / 100) !== Number(filters.status[0])) return false;
  }
  const text = filters.text.trim().toLowerCase();
  return text === '' || request.url.toLowerCase().includes(text) || String(request.status).includes(text);
}

/** A variable name from free text: "api.example.com:8443" -> "api_example_com_8443". */
export function variableName(text: string): string {
  return text.toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '');
}

/** Secret header names from the setting ("Authorization, Cookie, ..."). */
export function parseSecretHeaders(setting: string): string[] {
  return setting.split(',').map((name) => name.trim().toLowerCase()).filter((name) => name !== '');
}

interface Variable {
  key: string;
  value: string;
  type: 'default' | 'secret';
}

export interface PostmanExport {
  /** Postman Collection v2.1: no secret values. */
  readonly collection: Record<string, unknown>;
  /** Postman environment: base URLs and secret values. */
  readonly environment: Record<string, unknown>;
}

export interface ExportedResponses {
  readonly mode: ResponseMode;
  /** By the request's seq. */
  readonly bodies: ReadonlyMap<number, LoadedBody>;
}

/**
 * Selected requests as a Postman Collection v2.1, grouped in folders by
 * host. Each host becomes a {{baseUrl_<host>}} variable; secrets in headers,
 * addresses and bodies become variables too, and their values go only into
 * the environment. Base URLs are also collection variables, so the collection
 * works without the environment (with the secrets left to fill in).
 * With `responses`, each request that got a response has it as an example.
 */
export function toPostman(
  requests: readonly RequestDetails[], name: string, secretHeaders: readonly string[], responses?: ExportedResponses,
): PostmanExport {
  const secrets = new Set(secretHeaders.map((h) => h.toLowerCase()));
  const sentHeaders = requests.flatMap((r) => r.requestHeaders);
  // Secrets repeated elsewhere in requests. Not cookies: many hold ordinary
  // words, which would turn parts of addresses into variables.
  const repeated = knownSecrets(sentHeaders.filter(([name]) => name.toLowerCase() !== 'cookie'), secrets);
  // What a response may repeat, also of another request.
  const sentSecrets = new Set(knownSecrets(sentHeaders, secrets));
  const variables = new Map<string, Variable>();
  // Secret values by header, numbered when they differ.
  const secretValues = new Map<string, string>();
  const secretVariable = (name: string, value: string): string => {
    if (value.length >= 8) sentSecrets.add(value);
    const base = variableName(name) || 'secret';
    for (let n = 1; ; ++n) {
      const key = n === 1 ? base : `${base}_${n}`;
      const known = secretValues.get(key);
      if (known === undefined) {
        secretValues.set(key, value);
        variables.set(key, { key, value, type: 'secret' });
        return key;
      }
      if (known === value) return key;
    }
  };
  const variable: Replace = (name, value) => {
    // A repeated secret uses the variable it already has.
    const known = name === 'secret' ? [...secretValues].find(([, v]) => v === value)?.[0] : undefined;
    return `{{${known ?? secretVariable(name, value)}}}`;
  };
  /** A query or form value: its variable if it is or contains a secret. */
  const parameter = (name: string, value: string, sent: string): string => {
    if (value === '' || (!isSecretName(name) && hideInText(value, repeated) === value)) return sent;
    if (value.length >= 8) sentSecrets.add(value);
    return variable(name, sent);
  };
  const folders = new Map<string, Record<string, unknown>[]>();
  const examples: (() => void)[] = [];
  for (const request of requests) {
    let url: URL;
    try {
      url = new URL(request.url);
    } catch {
      continue;
    }
    const baseKey = `baseUrl_${variableName(url.host)}`;
    variables.set(baseKey, { key: baseKey, value: url.origin, type: 'default' });
    const headers = request.requestHeaders
      .filter(([header]) => !header.startsWith(':') && header.toLowerCase() !== 'content-length')
      .map(([header, value]) => ({
        key: header,
        value: secrets.has(header.toLowerCase()) || isSecretName(header)
          ? variable(header, value) : hideInText(value, repeated, variable),
      }));
    const pathname = hideInText(url.pathname, repeated, variable);
    const path = pathname.split('/').filter((part) => part !== '');
    // Text and decoded parameters, in the same order.
    const parts = url.search.slice(1).split('&').filter((part) => part !== '');
    const decoded = [...url.searchParams.entries()];
    const query = decoded.map(([key, value], i) => {
      const sent = parts[i]?.replace(/^[^=]*=?/, '') ?? '';
      const result = parameter(key, value, sent);
      if (result !== sent) parts[i] = `${parts[i]?.split('=', 1)[0] ?? ''}=${result}`;
      return { key, value: result === sent ? value : result };
    });
    const search = parts.length > 0 ? `?${parts.join('&')}` : '';
    const exported = {
      method: request.method,
      header: headers,
      url: {
        raw: `{{${baseKey}}}${pathname}${search}`,
        host: [`{{${baseKey}}}`],
        path,
        ...(query.length > 0 ? { query } : {}),
      },
      ...(request.postData !== undefined ? { body: postmanBody(request, repeated, parameter, variable) } : {}),
    };
    const item: Record<string, unknown> = { name: `${request.method} ${pathname}`, request: exported };
    if (responses !== undefined && responses.mode !== 'none' && request.status > 0) {
      const body = responses.bodies.get(request.seq) ?? { kind: 'empty' };
      const mode = responses.mode;
      // Once the secrets of all requests are known.
      examples.push(() => {
        const sent = [...sentSecrets].sort((a, b) => b.length - a.length);
        item['response'] = [toExample(request, body, exported, mode, secrets, sent)];
      });
    }
    const folder = folders.get(url.host) ?? [];
    folder.push(item);
    folders.set(url.host, folder);
  }
  for (const add of examples) add();
  const collection = {
    info: {
      name,
      schema: 'https://schema.getpostman.com/json/collection/v2.1.0/collection.json',
    },
    item: [...folders.entries()].map(([host, items]) => ({ name: host, item: items })),
    variable: [...variables.values()]
      .filter((v) => v.type === 'default')
      .map((v) => ({ key: v.key, value: v.value })),
  };
  const environment = {
    name: `${name} environment`,
    values: [...variables.values()].map((v) => ({ key: v.key, value: v.value, type: v.type, enabled: true })),
    _postman_variable_scope: 'environment',
  };
  return { collection, environment };
}

function postmanBody(
  request: RequestDetails, secrets: readonly string[],
  parameter: (name: string, value: string, sent: string) => string, variable: Replace,
): Record<string, unknown> {
  const body = request.postData ?? '';
  const type = request.requestHeaders.find(([h]) => h.toLowerCase() === 'content-type')?.[1].toLowerCase() ?? '';
  if (type.includes('application/x-www-form-urlencoded')) {
    return {
      mode: 'urlencoded',
      urlencoded: [...new URLSearchParams(body).entries()]
        .map(([key, value]) => ({ key, value: parameter(key, value, value) })),
    };
  }
  const raw = requestBodyWithVariables(body, secrets, variable);
  if (type.includes('json')) {
    return { mode: 'raw', raw, options: { raw: { language: 'json' } } };
  }
  return { mode: 'raw', raw };
}

/** A file name from free text: "Example API" -> "Example API.postman_collection.json". */
export function exportFileNames(name: string): { collection: string; environment: string } {
  const safe = name.replace(/[\\/:*?"<>|]+/g, '-').trim() || 'Requests';
  return {
    collection: `${safe}.postman_collection.json`,
    environment: `${safe}.postman_environment.json`,
  };
}

/** How many examples of an exported collection had to leave the body out. */
export function missingBodies(collection: Readonly<Record<string, unknown>>): number {
  const folders = collection['item'] as readonly { item: readonly { response?: readonly { name: string }[] }[] }[];
  return folders.flatMap((folder) => folder.item).flatMap((item) => item.response ?? [])
    .filter((example) => example.name.includes('(body left out: ')).length;
}

/** What the user is told after an export. */
export function exportNotice(count: number, mode: ResponseMode, withEnvironment: boolean, missing: number): string {
  const parts = [`Exported ${count} ${count === 1 ? 'request' : 'requests'}.`];
  if (withEnvironment) {
    parts.push('Import both files into Postman or Bruno; the environment file contains the secrets.');
  } else {
    parts.push('Secrets found in the requests are {{variables}} without their values.');
  }
  if (mode === 'full') {
    parts.push('The responses contain real data, which may include personal data; known secrets are hidden, but check '
      + 'the collection before you share it.');
  }
  if (missing > 0) {
    parts.push(`${missing} response ${missing === 1 ? 'body was' : 'bodies were'} left out; the example's name says why.`);
  }
  return parts.join(' ');
}

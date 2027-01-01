import { url } from '@kit.ArkTS';
import { BusinessError } from '@kit.BasicServicesKit';
import { rcp } from '@kit.RemoteCommunicationKit';
import { HttpClient, HuxerUIApplicationModule } from './HuxerUIApplicationModule';

// These event values match the application library transport.
enum HttpEvent { Headers, Body, Progress, Complete, Error, ReadUpload }

function requestHeaders(fields: string[][]): rcp.RequestHeaders {
  const headers: rcp.RequestHeaders = {};
  for (const field of fields) {
    const name = field[0].toLowerCase();
    const previous = headers[name];
    if (Array.isArray(previous)) {
      previous.push(field[1]);
    } else {
      headers[name] = previous === undefined ? field[1] : [previous, field[1]];
    }
  }
  return headers;
}

function responseHeaders(headers: rcp.ResponseHeaders): string[][] {
  const result: string[][] = [];
  for (const key of Object.keys(headers)) {
    const value = headers[key];
    if (Array.isArray(value)) {
      for (const item of value) {
        result.push([key, item]);
      }
    } else if (value !== undefined) {
      result.push([key, value]);
    }
  }
  return result;
}

class Request {
  private module: HuxerUIApplicationModule;
  private token: string;
  private address: string;
  private session: rcp.Session;
  private earlyHeaders: rcp.ResponseHeaders | undefined;
  private earlyStatus = 0;
  private redirectTo: string | undefined;
  private terminal = false;
  private headersSent = false;

  constructor(module: HuxerUIApplicationModule, token: string, address: string) {
    this.module = module;
    this.token = token;
    this.address = address;
    this.session = rcp.createSession();
  }

  async start(method: rcp.HttpMethod, fields: string[][], body: ArrayBuffer | undefined,
    proxy: string, redirect: string): Promise<void> {
    const events: rcp.HttpEventsHandler = {
      onUploadProgress: (_total: number, sent: number) => {
        if (!this.terminal) {
          this.module.httpEvent(this.token, HttpEvent.Progress, sent);
        }
      },
      onStatusCodeReceive: (status: number) => {
        this.earlyStatus = status;
        this.publishEarlyHeaders(redirect);
      },
      onHeaderReceive: (headers: rcp.ResponseHeaders) => {
        this.earlyHeaders = headers;
        this.publishEarlyHeaders(redirect);
      },
      onDataReceive: (data: ArrayBuffer) => {
        if (!this.terminal && !this.redirectTo && data.byteLength > 0) {
          return this.module.httpEvent(this.token, HttpEvent.Body, data) as Promise<void> | void;
        }
      }
    };
    const route: rcp.ProxyConfiguration = proxy === 'system' || proxy === 'no-proxy' ? proxy : { url: proxy };
    // Only an undefined body asks RCP to pull from the asynchronous input stream.
    const read: rcp.GetDataCallback = (maximum: number) => {
      return this.module.httpEvent(this.token, HttpEvent.ReadUpload, maximum) as Promise<ArrayBuffer>;
    };
    for (let count = 0; !this.terminal; ++count) {
      const content: rcp.RequestContent | undefined = body === undefined ? read :
        body.byteLength > 0 ? body : undefined;
      const request = new rcp.Request(this.address, method, requestHeaders(fields), content);
      request.configuration = {
        proxy: route,
        transfer: {
          autoRedirect: false,
          // The Runtime owns the deadline across redirects. Bound RCP read-ahead while a body promise is pending.
          timeout: { connectMs: 0, transferMs: 0 },
          pausePolicy: { receiving: { kind: 'cacheSize', size: 64 * 1024 } }
        },
        tracing: { httpEventsHandler: events }
      };
      const response = await this.session.fetch(request);
      if (this.terminal) return;
      if (!this.headersSent && !this.redirectTo) {
        this.earlyStatus = response.statusCode;
        this.earlyHeaders = response.headers;
        this.publishEarlyHeaders(redirect);
      }
      if (!this.redirectTo) {
        this.module.httpEvent(this.token, HttpEvent.Complete);
        return;
      }
      const next = new url.URL(this.redirectTo, this.address);
      const sameOrigin = new url.URL(this.address).origin === next.origin;
      if (count >= 20 || (next.protocol !== 'https:' && next.protocol !== 'http:') ||
        (!sameOrigin && redirect === 'same-origin')) {
        throw new Error('HuxerUI HTTP redirect rejected');
      }
      if (!sameOrigin) {
        const credentials = ['authorization', 'proxy-authorization', 'cookie'];
        fields = fields.filter(field => !credentials.includes(field[0].toLowerCase()));
      }
      if (response.statusCode === 303 || ([301, 302].includes(response.statusCode) && method === 'POST')) {
        method = method === 'HEAD' ? 'HEAD' : 'GET';
        body = new ArrayBuffer(0);
        fields = fields.filter(field => !['content-length', 'content-type', 'content-encoding', 'content-language',
          'content-location', 'transfer-encoding'].includes(field[0].toLowerCase()));
      } else if (body === undefined) {
        this.module.httpEvent(this.token, HttpEvent.Error, -3);
        return;
      }
      this.address = next.href;
      this.redirectTo = undefined;
    }
  }

  abort(): void {
    if (!this.terminal) {
      this.terminal = true;
      try {
        this.session.close();
      } catch (_) {}
    }
  }

  private publishEarlyHeaders(redirect: string): void {
    const headers = this.earlyHeaders;
    if (this.terminal || this.headersSent || this.earlyStatus === 0 || !headers) {
      return;
    }
    const status = this.earlyStatus;
    this.earlyStatus = 0;
    this.earlyHeaders = undefined;
    if (status < 200) {
      return;
    }
    if (redirect !== 'manual' && [301, 302, 303, 307, 308].includes(status) && headers.location) {
      this.redirectTo = headers.location;
      return;
    }
    this.headersSent = true;
    this.module.httpEvent(this.token, HttpEvent.Headers, this.address, status, responseHeaders(headers));
  }
}

export class HuxerUIHttp implements HttpClient {
  private module: HuxerUIApplicationModule;
  private requests: Map<string, Request> = new Map();

  constructor(module: HuxerUIApplicationModule) {
    this.module = module;
  }

  async start(token: string, address: string, method: string, fields: string[][], body: ArrayBuffer | undefined,
    proxy: string, redirect: string): Promise<void> {
    try {
      const request = new Request(this.module, token, address);
      this.requests.set(token, request);
      await request.start(method, fields, body, proxy, redirect);
    } catch (error) {
      this.module.httpEvent(token, HttpEvent.Error, (error as BusinessError).code ?? -1);
    } finally {
      this.abort(token);
    }
  }

  abort(token: string): void {
    const request = this.requests.get(token);
    this.requests.delete(token);
    request?.abort();
  }
}

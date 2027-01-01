import { common } from '@kit.AbilityKit';
import { NodeContent, UIContext as ArkUIContext, window } from '@kit.ArkUI';

export interface TextInput {
  connect(token: string, inputType: number, enterKey: number, capitalization: number): void;
  disconnect(): void;
  changeSelection(text: string, start: number, end: number): void;
  updateCursor(left: number, top: number, width: number, height: number): void;
  show(): void;
  hide(): void;
}

export interface HuxerUIPickedFile {
  fd: number;
  name: string;
  uri: string;
  writable: boolean;
  mimeType: string;
}

export interface FilePicker {
  readonly canSelectDirectory: boolean;
  readonly canOpenExternal: boolean;
  openFiles(token: string, multiple: boolean, extensions: string[], contentTypes: string[]): void;
  saveFile(token: string, source: string, name: string, extensions: string[], contentTypes: string[]): void;
  openDirectory(token: string, writable: boolean): void;
  accessFiles(token: string, operation: string, key: string, uris: string[]): void;
}

export interface SystemServices {
  readonly canSchedule: boolean;
  perform(token: string, operation: number, args: string[]): void;
}

export interface SystemTasks {
  readonly canContinue: boolean;
  readonly canRunOngoing: boolean;
  submit(token: string, identifier: string, ongoing: boolean, title: string, subtitle: string): number;
  release(token: string): number;
  reportProgress(token: string, percent: number): number;
  updatePresentation(token: string, title: string, subtitle: string): number;
  close(): number;
}

export interface BackgroundTasks {
  submit(id: number, delay: number, network: boolean, power: boolean): number;
  withdraw(id: number, network: boolean, power: boolean): number;
}

export interface HuxerUINotificationActivation {
  identifier: string;
  payload: string;
}

export interface HuxerUIActivation {
  notification?: HuxerUINotificationActivation;
  url?: string;
  files?: HuxerUIPickedFile[];
}

export interface HttpClient {
  start(token: string, address: string, method: string, fields: string[][], body: ArrayBuffer | undefined,
    proxy: string, redirect: string): void;
  abort(token: string): void;
}

export interface WindowOperations {
  open(id: string, width: number, height: number): void;
  close(id: string): void;
  show(id: string): void;
  hide(id: string): void;
  activate(id: string): void;
  quit(): void;
  setStatusBarBrightness(light: boolean): void;
  setPointerCursor(id: string, kind: number): void;
}

export interface StartOptions {
  locale: string;
  scale: number;
  /** A WorkScheduler process starts without a launch activation. */
  headless: boolean;
  activation?: HuxerUIActivation;
  services: SystemServices;
  http: HttpClient;
  files: FilePicker;
  extensions?: Object;
  systemTasks?: SystemTasks;
  backgroundTasks?: BackgroundTasks;
}

export interface WindowAttachment {
  owner: window.Window;
  context: ArkUIContext;
  scale: number;
  systemDark: boolean;
  textInput: TextInput;
  filePicker: FilePicker;
}

/** Physical pixels for the window, safe area and keyboard, sampled at the same scale. */
export interface SystemInsets {
  top: number;
  right: number;
  bottom: number;
  left: number;
  windowHeight: number;
  keyboard: window.Rect;
  scale: number;
}

export interface HuxerUIApplicationModule {
  start(context: common.Context, options: StartOptions): void;
  stop(): void;
  setActive(active: boolean): void;
  setConfiguration(locale: string, scale: number, systemDark: boolean): void;
  setWindowStage(mainId: string, operations: WindowOperations | undefined): void;
  completeOpenWindow(id: string, error: string | undefined): void;
  /** Returns whether the keyboard overlays the window, or undefined if the attachment is no longer requested. */
  attach(id: string, content: NodeContent, attachment: WindowAttachment): boolean | undefined;
  detach(id: string): void;
  setWindowPresentation(id: string, visible: boolean, focused: boolean): void;
  setSystemInsets(id: string, insets: SystemInsets): void;
  handleBack(id: string): boolean;
  scroll(id: string, x: number, y: number, deltaX: number, deltaY: number, touchpad: boolean, action: number,
    shift: boolean, control: boolean, alt: boolean): boolean;
  editText(id: string, token: string, command: number, first: number, second: number, text: string): void;
  readTextContext(id: string, token: string, query: number, length: number): string | number | undefined;
  completeOpenFiles(id: string, token: string, files: HuxerUIPickedFile[]): void;
  completeSaveFile(id: string, token: string, saved: boolean, files: HuxerUIPickedFile[]): void;
  completeFileAccess(token: string, files: HuxerUIPickedFile[], status: number, canPersist: boolean): void;
  completeSystemService(token: string, result: number): void;
  systemTaskEvent(token: string, event: number, result: number, message?: string): void;
  prepareBackgroundWork(directory: string, id: number): boolean;
  backgroundWorkEvent(id: number, start: boolean): void;
  readBackgroundWork(): number[] | undefined;
  reconcileBackgroundWork(missing: number[]): void;
  activate(activation: HuxerUIActivation): void;
  httpEvent(token: string, type: number, value?: string | number | ArrayBuffer, status?: number,
    headers?: string[][]): Promise<ArrayBuffer> | Promise<void> | void;
}

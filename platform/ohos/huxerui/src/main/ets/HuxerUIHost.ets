import { Configuration, ConfigurationConstant, UIAbility, Want, wantConstant } from '@kit.AbilityKit';
import { display, KeyboardAvoidMode, NodeContent, UIContext, window } from '@kit.ArkUI';
import { backgroundTaskManager } from '@kit.BackgroundTasksKit';
import { pointer } from '@kit.InputKit';
import { i18n } from '@kit.LocalizationKit';
import { HuxerUIActivation, HuxerUIApplicationModule, WindowOperations } from './HuxerUIApplicationModule';
import { HuxerUIBackgroundTasks } from './HuxerUIBackgroundTasks';
import { HuxerUIFilePicker, withGrantedFiles } from './HuxerUIFilePicker';
import { HuxerUIHttp } from './HuxerUIHttp';
import { HuxerUIPlatformExtensions } from './HuxerUIPlatform';
import { HuxerUISystemServices, notificationActivation } from './HuxerUISystemServices';
import { HuxerUISystemTasks } from './HuxerUISystemTasks';
import { HuxerUITextInput } from './HuxerUITextInput';

let applicationModule: HuxerUIApplicationModule | undefined;
let applicationWindows: HuxerUIWindows | undefined;
let nextStageId = 0;
let systemDark = false;

const systemAvoidAreaTypes: window.AvoidAreaType[] = [
  window.AvoidAreaType.TYPE_SYSTEM,
  window.AvoidAreaType.TYPE_CUTOUT,
  window.AvoidAreaType.TYPE_NAVIGATION_INDICATOR,
];

// Indexed by PointerCursorKind. Default releases the override so embedded ArkUI controls own their cursors.
const pointerStyles: pointer.PointerStyle[] = [
  pointer.PointerStyle.DEFAULT,
  pointer.PointerStyle.TEXT_CURSOR,
  pointer.PointerStyle.HAND_POINTING,
  pointer.PointerStyle.CROSS,
  pointer.PointerStyle.MOVE,
  pointer.PointerStyle.HAND_OPEN,
  pointer.PointerStyle.HAND_GRABBING,
  pointer.PointerStyle.WEST_EAST,
  pointer.PointerStyle.NORTH_SOUTH,
  pointer.PointerStyle.NORTH_EAST_SOUTH_WEST,
  pointer.PointerStyle.NORTH_WEST_SOUTH_EAST,
  pointer.PointerStyle.CURSOR_FORBID,
  pointer.PointerStyle.LOADING,
];

function displayScale(): number {
  try {
    return display.getDefaultDisplaySync().densityPixels;
  } catch (_) {
    return 1;
  }
}

function isFileUri(uri: string): boolean {
  const scheme = uri.substring(0, uri.indexOf(':')).toLowerCase();
  return scheme === 'file' || scheme === 'datashare';
}

function withActivation(want: Want | undefined, receive: (activation?: HuxerUIActivation) => void): void {
  const notification = notificationActivation(want);
  if (notification) {
    receive({ notification: notification });
    return;
  }
  if (!want || want.action !== 'ohos.want.action.viewData') {
    receive();
    return;
  }
  const uri = want.uri;
  if (uri && !isFileUri(uri)) {
    receive({ url: uri });
    return;
  }
  const uris: string[] = uri ? [uri] : [];
  const streams = want.parameters?.[wantConstant.Params.PARAMS_STREAM];
  if (streams !== undefined) {
    if (!Array.isArray(streams)) {
      receive();
      return;
    }
    for (const entry of streams as string[]) {
      if (typeof entry !== 'string' || !isFileUri(entry)) {
        receive();
        return;
      }
      if (!uris.includes(entry)) {
        uris.push(entry);
      }
    }
  }
  const writable = ((want.flags ?? 0) & wantConstant.Flags.FLAG_AUTH_WRITE_URI_PERMISSION) !== 0;
  withGrantedFiles(uris, writable, files => receive(files ? { files: files } : undefined));
}

const windowStorageKey = 'huxeruiWindow';

class HuxerUIWindows implements WindowOperations {
  readonly mainId: string = 'main-' + (++nextStageId).toString();
  private stage: window.WindowStage;
  private module: HuxerUIApplicationModule;
  private terminate: () => Promise<void>;
  private windows: Map<string, window.Window> = new Map();
  private opening: Set<string> = new Set();
  private closing: Set<string> = new Set();

  constructor(stage: window.WindowStage, module: HuxerUIApplicationModule, terminate: () => Promise<void>) {
    this.stage = stage;
    this.module = module;
    this.terminate = terminate;
    this.windows.set(this.mainId, stage.getMainWindowSync());
    this.module.setWindowStage(this.mainId, this);
  }

  id(context?: UIContext): string {
    return context?.getSharedLocalStorage()?.get<string>(windowStorageKey) ?? this.mainId;
  }

  get(id: string): window.Window | undefined {
    return this.windows.get(id);
  }

  async loadMain(): Promise<void> {
    const main = this.windows.get(this.mainId);
    if (!main) return;
    try {
      await main.setWindowLayoutFullScreen(true);
    } catch (error) {
      console.warn(`HuxerUI could not enable immersive layout: ${error}`);
    }
    if (this.windows.has(this.mainId)) {
      await this.stage.loadContent('pages/Index', this.storage(this.mainId));
    }
  }

  async open(id: string, width: number, height: number): Promise<void> {
    this.opening.add(id);
    try {
      const child = await this.stage.createSubWindow('huxerui-' + id);
      // The creation promise may finish after the Task was canceled or its stage was destroyed.
      if (!this.opening.has(id)) {
        await child.destroyWindow();
        return;
      }
      this.windows.set(id, child);
      const bounds = this.stage.getMainWindowSync().getWindowProperties().windowRect;
      const scale = displayScale();
      const w = Math.max(1, Math.min(Math.round(width * scale), bounds.width));
      const h = Math.max(1, Math.min(Math.round(height * scale), bounds.height));
      try {
        await child.resize(w, h);
        await child.moveWindowTo(bounds.left + Math.floor((bounds.width - w) / 2),
          bounds.top + Math.floor((bounds.height - h) / 2));
      } catch (error) {
        console.warn(`HuxerUI could not set the preferred OHOS child window size or position: ${error}`);
      }
      if (!this.opening.has(id)) return;
      await child.loadContent('pages/Index', this.storage(id));
      if (!this.opening.has(id)) return;
      await child.showWindow();
      if (this.opening.delete(id)) {
        this.module.completeOpenWindow(id, undefined);
      }
    } catch (error) {
      this.failOpen(id, `HuxerUI could not open an OHOS window: ${error}`);
    }
  }

  close(id: string): void {
    this.opening.delete(id);
    void this.update(id, async child => {
      this.closing.add(id);
      try {
        await child.destroyWindow();
        this.forget(id);
      } finally {
        this.closing.delete(id);
      }
    });
  }

  show(id: string): void {
    void this.update(id, child => child.showWindow());
  }

  hide(id: string): void {
    void this.update(id, child => child.minimize());
  }

  activate(id: string): void {
    void this.update(id, child => child.isWindowShowing() ? child.raiseToAppTop() : child.showWindow());
  }

  quit(): void {
    this.opening.clear();
    // Let the C++ shutdown callback return before retiring the ability.
    void Promise.resolve().then(this.terminate).catch((error: Error): void => {
      console.warn(`HuxerUI could not terminate the OHOS ability: ${error}`);
    });
  }

  async setStatusBarBrightness(light: boolean): Promise<void> {
    const main = this.windows.get(this.mainId);
    if (!main) return;
    try {
      await main.setWindowSystemBarProperties({
        statusBarColor: '#00000000',
        statusBarContentColor: light ? '#FFFFFFFF' : '#FF000000',
      });
    } catch (error) {
      console.warn(`HuxerUI could not set the status bar appearance: ${error}`);
    }
  }

  setPointerCursor(id: string, kind: number): void {
    const owner = this.windows.get(id);
    if (!owner || this.closing.has(id)) return;
    try {
      const cursor = owner.getUIContext().getCursorController();
      const style = pointerStyles[kind] ?? pointer.PointerStyle.DEFAULT;
      if (style === pointer.PointerStyle.DEFAULT) cursor.restoreDefault();
      else cursor.setCursor(style);
    } catch (error) {
      console.warn(`HuxerUI could not set the pointer cursor: ${error}`);
    }
  }

  forget(id: string): void {
    this.windows.delete(id);
    this.module.detach(id);
  }

  dispose(): void {
    this.module.setWindowStage(this.mainId, undefined);
    this.opening.clear();
    this.windows.delete(this.mainId);
    this.windows.forEach((_: window.Window, id: string): void => this.close(id));
  }

  failOpen(id: string, message: string): void {
    if (this.opening.delete(id)) {
      this.module.completeOpenWindow(id, message);
      this.close(id);
    }
  }

  private storage(id: string): LocalStorage {
    const storage = new LocalStorage();
    storage.setOrCreate(windowStorageKey, id);
    return storage;
  }

  private async update(id: string, action: (child: window.Window) => Promise<void>): Promise<void> {
    const child = this.windows.get(id);
    if (!child || this.closing.has(id)) return;
    try {
      await action(child);
    } catch (error) {
      console.warn(`HuxerUI could not update the OHOS window ${id}: ${error}`);
    }
  }
}

/** Hosts the HuxerUI application and loads `pages/Index` when its window is ready. */
export abstract class HuxerUIAbility extends UIAbility {
  private backgroundTasks?: HuxerUIBackgroundTasks;

  /** Returns the default export of the application's HuxerUI shared library, such as `libmy_app.so`. */
  protected abstract getApplicationModule(): HuxerUIApplicationModule;

  /** Supplies ArkTS factory objects for the C++ application's registered platform modules and views. */
  protected getPlatformExtensions(): HuxerUIPlatformExtensions | undefined { return undefined; }

  /** Maps C++ system task declaration identifiers to this ability's declared continuous background modes. */
  protected getSystemTaskModes(): Map<string, backgroundTaskManager.BackgroundTaskMode> { return new Map(); }

  /** Returns the name of this app's declared HuxerUIBackgroundTaskExtensionAbility, when configured. */
  protected getBackgroundTaskAbility(): string | undefined { return undefined; }

  onCreate(want?: Want): void {
    const module = this.getApplicationModule();
    const ability = this.context.abilityInfo;
    const services = new HuxerUISystemServices(module, this.context, ability.bundleName, ability.name, this.context);
    const files = new HuxerUIFilePicker(module, this.context);
    const tasks = new HuxerUISystemTasks(module, this.context, this.getSystemTaskModes());
    const extension = this.getBackgroundTaskAbility();
    if (extension && canIUse('SystemCapability.ResourceSchedule.WorkScheduler')) {
      this.backgroundTasks = new HuxerUIBackgroundTasks(module, ability.bundleName, extension);
    }
    systemDark = this.context.config.colorMode === ConfigurationConstant.ColorMode.COLOR_MODE_DARK;
    withActivation(want, activation => {
      module.start(this.context, {
        locale: i18n.System.getSystemLocaleInstance().toString(),
        scale: displayScale(),
        headless: false,
        activation: activation,
        services: services,
        http: new HuxerUIHttp(module),
        files: files,
        extensions: this.getPlatformExtensions(),
        systemTasks: tasks,
        backgroundTasks: this.backgroundTasks,
      });
      this.backgroundTasks?.watch();
    });
    applicationModule = module;
  }

  onWindowStageCreate(stage: window.WindowStage): void {
    if (!applicationModule) return;
    const windows = new HuxerUIWindows(stage, applicationModule, () => {
      this.closeWindowStage();
      return this.context.terminateSelf();
    });
    applicationWindows = windows;
    void windows.loadMain().catch((error: Error): void => {
      console.error(`HuxerUI could not load the application page: ${error}`);
    });
  }

  onWindowStageDestroy(): void {
    this.closeWindowStage();
  }

  onForeground(): void {
    applicationModule?.setActive(true);
    this.backgroundTasks?.watch();
  }

  onBackground(): void {
    applicationModule?.setActive(false);
  }

  onConfigurationUpdate(configuration: Configuration = this.context.config): void {
    if (configuration.colorMode !== undefined) {
      systemDark = configuration.colorMode === ConfigurationConstant.ColorMode.COLOR_MODE_DARK;
    }
    applicationModule?.setConfiguration(i18n.System.getSystemLocaleInstance().toString(), displayScale(), systemDark);
  }

  onNewWant(want: Want): void {
    withActivation(want, activation => {
      if (activation) {
        applicationModule?.activate(activation);
      }
    });
  }

  onDestroy(): void {
    this.closeWindowStage();
    this.backgroundTasks?.close();
    applicationModule?.stop();
    this.backgroundTasks = undefined;
    applicationModule = undefined;
  }

  private closeWindowStage(): void {
    const windows = applicationWindows;
    applicationWindows = undefined;
    windows?.dispose();
  }
}

/**
 * Forwards the page's back action to HuxerUI.
 * @param context The originating page's UI context. Omit it when forwarding only from the main window.
 * @returns True when HuxerUI handled the action.
 */
export function handleHuxerUIBack(context?: UIContext): boolean {
  const id = applicationWindows?.id(context);
  return id !== undefined && (applicationModule?.handleBack(id) ?? false);
}

/** Attaches one ArkUI page to its HuxerUI window in the running application. */
@Component
export struct HuxerUISurface {
  private surface: NodeContent = new NodeContent();
  private attachedWindow?: window.Window;
  private attachedId: string = '';

  private updatePresentation = (event?: window.WindowEventType): void => {
    const owner = this.attachedWindow;
    if (!owner) return;
    if (event === window.WindowEventType.WINDOW_DESTROYED) {
      applicationWindows?.forget(this.attachedId);
    } else {
      applicationModule?.setWindowPresentation(this.attachedId, owner.isWindowShowing(), owner.isFocused());
    }
  };

  private updateInsets = (): void => {
    const owner = this.attachedWindow;
    if (!owner) return;
    const properties = owner.getWindowProperties();
    let top = 0;
    let right = 0;
    let bottom = 0;
    let left = 0;
    if (properties.isLayoutFullScreen) {
      for (const type of systemAvoidAreaTypes) {
        const area = owner.getWindowAvoidArea(type);
        // A cutout rectangle can start inside the window edge.
        if (area.topRect.height > 0) {
          top = Math.max(top, area.topRect.top + area.topRect.height);
        }
        if (area.rightRect.width > 0) {
          right = Math.max(right, properties.windowRect.width - area.rightRect.left);
        }
        if (area.bottomRect.height > 0) {
          bottom = Math.max(bottom, properties.windowRect.height - area.bottomRect.top);
        }
        if (area.leftRect.width > 0) {
          left = Math.max(left, area.leftRect.left + area.leftRect.width);
        }
      }
    }
    const keyboard = owner.getWindowAvoidArea(window.AvoidAreaType.TYPE_KEYBOARD).bottomRect;
    applicationModule?.setSystemInsets(this.attachedId, {
      top: top,
      right: right,
      bottom: bottom,
      left: left,
      windowHeight: properties.windowRect.height,
      keyboard: keyboard,
      scale: this.getUIContext().vp2px(1),
    });
  };

  build() {
    Column() {
      ContentSlot(this.surface)
    }
    .width('100%')
    .height('100%')
    .onAxisEvent((event: AxisEvent): void => {
      if (this.attachedWindow && event.action !== AxisAction.NONE) {
        const touchpad = event.sourceTool === SourceTool.TOUCHPAD || event.source === SourceType.TouchScreen;
        const update = event.action === AxisAction.UPDATE;
        if (touchpad || (update && event.source === SourceType.Mouse)) {
          // Begin can repeat the first delta. Preserve gesture boundaries but only move on Update.
          const consumed = applicationModule?.scroll(this.attachedId, event.x, event.y,
            update ? event.getHorizontalAxisValue() : 0, update ? event.getVerticalAxisValue() : 0,
            touchpad, event.action, event.getModifierKeyState?.(['Shift']) ?? false,
            event.getModifierKeyState?.(['Ctrl']) ?? false, event.getModifierKeyState?.(['Alt']) ?? false);
          if (consumed) return;
        }
      }
      event.propagation();
    })
    .onAttach(() => {
      const context = this.getUIContext();
      const windows = applicationWindows;
      const module = applicationModule;
      const id = windows?.id(context);
      const owner = id === undefined ? undefined : windows?.get(id);
      if (!windows || !module || !owner || id === undefined) return;
      const main = id === windows.mainId;
      const hostContext = context.getHostContext();
      if (!hostContext) return;
      let overlay: boolean | undefined;
      try {
        overlay = module.attach(id, this.surface, {
          owner: owner,
          context: context,
          scale: context.vp2px(1),
          systemDark: systemDark,
          textInput: new HuxerUITextInput(module, id, owner.getWindowProperties().id),
          filePicker: new HuxerUIFilePicker(module, hostContext, true, id, main ? undefined : owner),
        });
      } catch (error) {
        if (main) throw new Error(`HuxerUI could not attach the OHOS main window: ${error}`);
        windows.failOpen(id, `HuxerUI could not attach the OHOS child window: ${error}`);
        return;
      }
      // A canceled child can finish loading its page after the open request has retired.
      if (overlay === undefined) return;
      this.attachedWindow = owner;
      this.attachedId = id;
      context.setKeyboardAvoidMode(overlay ? KeyboardAvoidMode.NONE : KeyboardAvoidMode.RESIZE);
      owner.on('avoidAreaChange', this.updateInsets);
      owner.on('windowSizeChange', this.updateInsets);
      owner.on('windowEvent', this.updatePresentation);
      this.updateInsets();
      this.updatePresentation();
    })
    .onDetach(() => {
      const owner = this.attachedWindow;
      if (!owner) return;
      const id = this.attachedId;
      this.attachedWindow = undefined;
      this.attachedId = '';
      try {
        owner.off('avoidAreaChange', this.updateInsets);
        owner.off('windowSizeChange', this.updateInsets);
        owner.off('windowEvent', this.updatePresentation);
      } catch (_) {
        // The system can destroy the window before ArkUI detaches the content.
      }
      applicationModule?.detach(id);
    })
  }
}

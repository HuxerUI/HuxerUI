import { common, Want, wantConstant } from '@kit.AbilityKit';
import { preferences, uniformTypeDescriptor } from '@kit.ArkData';
import { util } from '@kit.ArkTS';
import { window } from '@kit.ArkUI';
import { BusinessError, deviceInfo } from '@kit.BasicServicesKit';
import { fileIo, fileShare, picker } from '@kit.CoreFileKit';
import { FilePicker, HuxerUIApplicationModule, HuxerUIPickedFile } from './HuxerUIApplicationModule';

// Match the application library's file access result codes.
enum AccessStatus { Success, NotFound, Denied, Unsupported, TooLarge, Failed }

function fileMimeType(name: string): string {
  const dot = name.lastIndexOf('.');
  if (dot > 0 && dot + 1 < name.length) {
    try {
      const type = uniformTypeDescriptor.getUniformDataTypeByFilenameExtension(name.substring(dot).toLowerCase());
      const mimes = uniformTypeDescriptor.getTypeDescriptor(type).mimeTypes;
      return mimes.length > 0 ? mimes[0] : '';
    } catch (_) {}
  }
  return '';
}

function fileSuffixes(extensions: string[], contentTypes: string[]): string[] {
  const suffixes = new Set<string>();
  for (const extension of extensions) suffixes.add('.' + extension.toLowerCase());
  // A wildcard or unknown type cannot be expressed as a finite suffix list. Keep the picker unrestricted.
  for (const mime of contentTypes) {
    if (mime.includes('*')) return [];
    try {
      const types = uniformTypeDescriptor.getUniformDataTypesByMIMEType(mime.toLowerCase());
      let mapped = false;
      for (const type of types) {
        const descriptor = uniformTypeDescriptor.getTypeDescriptor(type);
        for (const extension of descriptor.filenameExtensions) {
          if (extension.length === 0) continue;
          suffixes.add((extension.startsWith('.') ? extension : '.' + extension).toLowerCase());
          mapped = true;
        }
      }
      if (!mapped) return [];
    } catch (_) {
      return [];
    }
  }
  const values = Array.from(suffixes);
  return values.some(value => value.includes(',') || value.includes('|')) ? [] : values;
}

function pickedFile(file: fileIo.File, uri: string, writable: boolean): HuxerUIPickedFile {
  return { fd: file.fd, name: file.name, uri: uri, writable: writable, mimeType: fileMimeType(file.name) };
}

export function withGrantedFiles(uris: string[], writable: boolean,
  receive: (files?: HuxerUIPickedFile[]) => void): void {
  const opened: fileIo.File[] = [];
  const files: HuxerUIPickedFile[] = [];
  try {
    try {
      for (const uri of uris) {
        let file: fileIo.File | undefined;
        if (writable) {
          try {
            file = fileIo.openSync(uri, fileIo.OpenMode.READ_WRITE);
          } catch (_) {}
        }
        const canWrite = file !== undefined;
        file = file ?? fileIo.openSync(uri, fileIo.OpenMode.READ_ONLY);
        opened.push(file);
        files.push(pickedFile(file, uri, canWrite));
      }
    } catch (_) {
      files.length = 0;
    }
    // The application library duplicates the descriptors before the ability callback returns.
    receive(files.length > 0 ? files : undefined);
  } finally {
    for (const file of opened) {
      try {
        fileIo.closeSync(file);
      } catch (_) {}
    }
  }
}

export class HuxerUIFilePicker implements FilePicker {
  readonly canSelectDirectory: boolean;
  readonly canOpenExternal: boolean;
  private module: HuxerUIApplicationModule;
  private context: common.Context;
  private windowId: string;
  private childWindow?: window.Window;
  private accessQueue: Promise<void> = Promise.resolve();

  constructor(module: HuxerUIApplicationModule, context: common.Context, hasWindow: boolean = true,
    windowId: string = '', childWindow?: window.Window) {
    this.module = module;
    this.context = context;
    this.windowId = windowId;
    this.childWindow = childWindow;
    this.canOpenExternal = hasWindow;
    this.canSelectDirectory = hasWindow && canIUse('SystemCapability.FileManagement.UserFileService.FolderSelection') &&
      (deviceInfo.deviceType !== 'phone' || deviceInfo.sdkApiVersion >= 26);
  }

  retainPlatformFile<T>(uri: string, writable: boolean, retain: (files: HuxerUIPickedFile[]) => T): T | undefined {
    let result: T | undefined;
    withGrantedFiles([uri], writable, (files) => {
      if (files !== undefined) {
        result = retain(files);
      }
    });
    return result;
  }

  async openFiles(token: string, multiple: boolean, extensions: string[], contentTypes: string[]): Promise<void> {
    const options = new picker.DocumentSelectOptions();
    options.maxSelectNumber = multiple ? 500 : 1;
    // Selection accepts a group of suffixes in one filter. Saving requires a separate choice per suffix.
    const filter = fileSuffixes(extensions, contentTypes).join(',');
    if (filter.length > 0 && filter.length <= 100) {
      options.fileSuffixFilters = [filter];
    }
    await this.select(token, options, true);
  }

  async saveFile(token: string, source: string, name: string, extensions: string[],
    contentTypes: string[]): Promise<void> {
    let destination: string | undefined;
    try {
      const options = new picker.DocumentSaveOptions();
      options.newFileNames = [name];
      const suffixes = fileSuffixes(extensions, contentTypes);
      if (suffixes.length > 0) {
        options.fileSuffixChoices = suffixes;
      }
      const uris = await this.createPicker().save(options);
      if (uris.length > 0) {
        const file = await fileIo.open(uris[0], fileIo.OpenMode.WRITE_ONLY);
        try {
          await fileIo.copyFile(source, file.fd);
        } finally {
          await fileIo.close(file);
        }
        destination = uris[0];
      }
    } catch (_) {}
    if (destination === undefined) {
      this.module.completeSaveFile(this.windowId, token, false, []);
      return;
    }
    // A provider may allow export without granting access to the saved document.
    withGrantedFiles([destination], true, (files) => {
      this.module.completeSaveFile(this.windowId, token, true, files ?? []);
    });
  }

  async openDirectory(token: string, writable: boolean): Promise<void> {
    const options = new picker.DocumentSelectOptions();
    options.selectMode = picker.DocumentSelectMode.FOLDER;
    options.maxSelectNumber = 1;
    await this.select(token, options, writable);
  }

  async accessFiles(token: string, operation: string, key: string, uris: string[]): Promise<void> {
    if (operation === 'viewUri' || operation === 'viewFile') {
      const status = await this.viewData(uris[0], operation === 'viewFile' ? key : undefined);
      this.module.completeFileAccess(token, [], status, false);
      return;
    }
    if (operation === 'open') {
      await this.completeAccess(token, uris);
      return;
    }
    // Serialize changes to remembered keys so a URI grant is revoked only when no other key references it.
    const task = this.accessQueue.then(async (): Promise<void> => {
      await this.completeAccess(token, uris, operation, key);
    });
    // A failed native callback must not prevent later requests from reaching the system.
    this.accessQueue = task.catch(() => {});
    await task;
  }

  private createPicker(): picker.DocumentViewPicker {
    return this.childWindow ? new picker.DocumentViewPicker(this.context, this.childWindow) :
      new picker.DocumentViewPicker(this.context);
  }

  private async select(token: string, options: picker.DocumentSelectOptions, writable: boolean): Promise<void> {
    const opened: fileIo.File[] = [];
    const files: HuxerUIPickedFile[] = [];
    try {
      const uris = await this.createPicker().select(options);
      await this.openReferences(uris, opened, files, writable, options.selectMode === picker.DocumentSelectMode.FOLDER);
    } catch (_) {
      files.length = 0;
    }
    try {
      // The application library duplicates the descriptors before this callback returns.
      this.module.completeOpenFiles(this.windowId, token, files);
    } finally {
      for (const file of opened) {
        fileIo.closeSync(file);
      }
    }
  }

  private async openReferences(uris: string[], opened: fileIo.File[], files: HuxerUIPickedFile[],
    writable: boolean = false, directory: boolean = false): Promise<void> {
    for (const uri of uris) {
      let file: fileIo.File | undefined;
      if (writable && !directory) {
        try {
          file = await fileIo.open(uri, fileIo.OpenMode.READ_WRITE);
        } catch (_) {}
      }
      const canWrite = file !== undefined || (writable && directory);
      file = file ?? await fileIo.open(uri, fileIo.OpenMode.READ_ONLY);
      opened.push(file);
      files.push(pickedFile(file, uri, canWrite));
    }
  }

  private async viewData(uri: string, fileMime?: string): Promise<AccessStatus> {
    if (!this.canOpenExternal) return AccessStatus.Unsupported;
    const want: Want = { action: 'ohos.want.action.viewData', uri: uri };
    // Only file operations can delegate the application's read grant to another ability.
    if (fileMime !== undefined) {
      want.flags = wantConstant.Flags.FLAG_AUTH_READ_URI_PERMISSION;
      const mime = fileMime || fileMimeType(uri);
      if (mime) want.type = mime;
    } else if (uri.substring(0, uri.indexOf(':')).toLowerCase() === 'datashare') {
      return AccessStatus.Unsupported;
    }
    try {
      await (this.context as common.UIAbilityContext).startAbility(want);
      return AccessStatus.Success;
    } catch (_) {
      return AccessStatus.Failed;
    }
  }

  private async completeAccess(token: string, uris: string[], operation: string = 'open',
    key: string = ''): Promise<void> {
    const opened: fileIo.File[] = [];
    const files: HuxerUIPickedFile[] = [];
    const storageKey = 'file:' + key;
    let status = AccessStatus.Success;
    try {
      if (operation === 'open') {
        await this.openReferences(uris, opened, files);
      } else if (!canIUse('SystemCapability.FileManagement.AppFileService.FolderAuthorization')) {
        status = AccessStatus.Unsupported;
      } else if (util.TextEncoder.create().encodeInto(storageKey).length > preferences.MAX_KEY_LENGTH) {
        status = AccessStatus.TooLarge;
      } else {
        const store = await preferences.getPreferences(this.context, { name: 'huxerui_file_access' });
        const previous = await store.get(storageKey, '') as string;
        if (operation === 'remember') {
          await this.remember(store, storageKey, previous, uris[0]);
        } else if (operation === 'forget') {
          if (previous.length > 0) {
            await this.revokeIfUnused(store, storageKey, previous);
            await store.delete(storageKey);
            await store.flush();
          }
        } else if (previous.length === 0) {
          status = AccessStatus.NotFound;
        } else {
          await fileShare.activatePermission([this.readPolicy(previous)]);
          await this.openReferences([previous], opened, files);
        }
      }
    } catch (error) {
      const code = (error as BusinessError).code;
      if (code === 201 || code === 13900001 || code === 13900012) {
        status = AccessStatus.Denied;
      } else if (code === 801) {
        status = AccessStatus.Unsupported;
      } else if (code === 13900002) {
        status = AccessStatus.NotFound;
      } else {
        status = AccessStatus.Failed;
      }
      files.length = 0;
    }
    try {
      this.module.completeFileAccess(token, files, status, operation === 'restore');
    } finally {
      for (const file of opened) {
        fileIo.closeSync(file);
      }
    }
  }

  private readPolicy(uri: string): fileShare.PolicyInfo {
    return { uri: uri, operationMode: fileShare.OperationMode.READ_MODE };
  }

  private async revokeIfUnused(store: preferences.Preferences, key: string, uri: string): Promise<void> {
    const entries = await store.getAll() as Record<string, preferences.ValueType>;
    if (!Object.keys(entries).some((entry: string): boolean => entry !== key && entries[entry] === uri)) {
      const policies = [this.readPolicy(uri)];
      const persisted = await fileShare.checkPersistentPermission(policies);
      if (persisted[0]) {
        await fileShare.revokePermission(policies);
      }
    }
  }

  private async remember(store: preferences.Preferences, key: string, previous: string, uri: string): Promise<void> {
    await fileShare.persistPermission([this.readPolicy(uri)]);
    if (previous === uri) {
      return;
    }
    try {
      await store.put(key, uri);
      await store.flush();
    } catch (_) {
      if (previous.length > 0) {
        await store.put(key, previous);
      } else {
        await store.delete(key);
      }
      await this.revokeIfUnused(store, key, uri);
      throw new Error('HuxerUI could not save the OHOS file grant');
    }
    if (previous.length > 0) {
      await this.revokeIfUnused(store, key, previous);
    }
  }
}

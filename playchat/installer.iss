; PlayChat beta: independent TSF registration, bundled offline translator, no scheduled services.
#define ProductVersion "0.2.0-beta.11"
#define Payload "stage\package"
[Setup]
AppId={{2EB581A1-B580-56C0-9EA5-5EA89FC5F0B9}
AppName=PlayChat 本地翻译输入法
AppVersion={#ProductVersion}
AppPublisher=PlayChat (based on Metasequoia IME)
DefaultDirName={autopf}\PlayChatIME
DefaultGroupName=PlayChat 本地翻译输入法
OutputDir=..\..\downloads
OutputBaseFilename=PlayChat-IME-win-x64-{#ProductVersion}-unsigned
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
PrivilegesRequired=admin
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
DisableProgramGroupPage=yes
CloseApplications=no
RestartApplications=no
UninstallDisplayName=PlayChat 本地翻译输入法
UninstallDisplayIcon={app}\tip64\PlayChatImeTsf.dll

[Languages]
Name: "chinesesimp"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Files]
Source: "{#Payload}\tip64\PlayChatImeTsf.dll"; DestDir: "{app}\tip64"; Flags: ignoreversion regserver 64bit restartreplace uninsrestartdelete
Source: "{#Payload}\tip32\PlayChatImeTsf.dll"; DestDir: "{app}\tip32"; Flags: ignoreversion regserver 32bit restartreplace uninsrestartdelete
Source: "{#Payload}\bin\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Payload}\data\*"; DestDir: "{localappdata}\PlayChatIME\data"; Flags: onlyifdoesntexist uninsneveruninstall recursesubdirs createallsubdirs
Source: "{#Payload}\licenses\*"; DestDir: "{app}\licenses"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Payload}\使用说明.txt"; DestDir: "{app}"; Flags: ignoreversion isreadme
Source: "{#Payload}\manifest.json"; DestDir: "{app}"; Flags: ignoreversion

[Registry]
Root: HKLM; Subkey: "Software\PlayChat\PlayChatIME"; ValueType: string; ValueName: "DataDir"; ValueData: "{localappdata}\PlayChatIME\data"; Flags: uninsdeletekey
Root: HKLM; Subkey: "Software\PlayChat\PlayChatIME"; ValueType: string; ValueName: "ServerPath"; ValueData: "{app}\PlayChatImeServer.exe"

[Icons]
Name: "{group}\启动 PlayChat 翻译输入法"; Filename: "{app}\PlayChatImeServer.exe"
Name: "{group}\使用说明"; Filename: "{app}\使用说明.txt"
Name: "{group}\卸载 PlayChat"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\translator\runtime\node.exe"; Parameters: """{app}\translator\migrate_config.mjs"""; Flags: runhidden runasoriginaluser waituntilterminated skipifdoesntexist
Filename: "{app}\PlayChatImeSettings.exe"; Parameters: "--register-profile"; Flags: runasoriginaluser waituntilterminated
Filename: "{app}\PlayChatImeServer.exe"; Parameters: "--watchdog-managed"; Description: "启动 PlayChat 本地翻译输入法"; Flags: nowait postinstall skipifsilent runasoriginaluser

[UninstallRun]
Filename: "{app}\PlayChatImeSettings.exe"; Parameters: "--unregister-profile"; Flags: runhidden skipifdoesntexist waituntilterminated; RunOnceId: "RemovePlayChatUserProfile"
Filename: "{sys}\taskkill.exe"; Parameters: "/IM PlayChatImeSettings.exe /F"; Flags: runhidden skipifdoesntexist; RunOnceId: "StopPlayChatSettings"
Filename: "{sys}\taskkill.exe"; Parameters: "/IM PlayChatImeServer.exe /F"; Flags: runhidden skipifdoesntexist; RunOnceId: "StopPlayChatServer"

[Code]
procedure StopProcess(const ImageName: String);
var
  ResultCode: Integer;
begin
  Exec(
    ExpandConstant('{sys}\taskkill.exe'),
    '/F /IM "' + ImageName + '"',
    '',
    SW_HIDE,
    ewWaitUntilTerminated,
    ResultCode
  );
end;

procedure StopSettingsProcess;
var
  SettingsWindow: HWND;
  WaitedMs: Integer;
begin
  SettingsWindow := FindWindowByClassName('PlayChatImeSettingsWindow');
  if SettingsWindow <> 0 then
  begin
    PostMessage(SettingsWindow, 32773, 0, 0);
    WaitedMs := 0;
    while (WaitedMs < 1500) and (FindWindowByClassName('PlayChatImeSettingsWindow') <> 0) do
    begin
      Sleep(100);
      WaitedMs := WaitedMs + 100;
    end;
  end;
  StopProcess('PlayChatImeSettings.exe');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  // Prevent PlayChatImeTsf.dll from auto-launching PlayChatImeServer.exe mid-upgrade.
  CreateMutex('Local\PlayChatImeServer.Launch');
  StopSettingsProcess;
  StopProcess('PlayChatImeEmojiPanel.exe');
  StopProcess('PlayChatImeKeyboardPanel.exe');
  StopProcess('PlayChatImeDictionaryReplay.exe');
  StopProcess('PlayChatImeDictionaryBuild.exe');
  // node.exe worker is bound to PlayChatImeServer.exe via JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE.
  StopProcess('PlayChatImeServer.exe');
  Sleep(400);
end;

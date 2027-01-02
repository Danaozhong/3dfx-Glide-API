; 3dfx Voodoo KMDF / IDD / Glide Windows Installer (Inno Setup 6)
;
; Build locally (from repository root):
;   iscc /DSourceDir=package /DBuildConfig=Release /DOutputDir=installer_out installer\voodoo_setup.iss

#ifndef SourceDir
  #define SourceDir "..\package"
#endif
#ifndef BuildConfig
  #define BuildConfig "Release"
#endif
#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifndef OutputDir
  #define OutputDir "..\installer_out"
#endif

[Setup]
AppId={{7F6A8E4B-3DF0-4B21-9A63-5500BA50EE01}
AppName=3dfx Voodoo Display Drivers
AppVersion={#AppVersion} ({#BuildConfig})
AppPublisher=3dfx Interactive, Inc.
DefaultDirName={autopf}\3dfx Voodoo Driver
DefaultGroupName=3dfx Voodoo Driver
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
WizardStyle=modern
Compression=lzma2
SolidCompression=yes
OutputDir={#OutputDir}
OutputBaseFilename=VoodooDriverSetup_{#BuildConfig}
UninstallDisplayName=3dfx Voodoo Drivers & Glide ({#BuildConfig})

[Files]
; KMDF kernel driver package + test-signing certificate
Source: "{#SourceDir}\voodoo_kmdf.sys"; DestDir: "{app}\drivers"; Flags: ignoreversion
Source: "{#SourceDir}\voodoo_kmdf.inf"; DestDir: "{app}\drivers"; Flags: ignoreversion
Source: "{#SourceDir}\voodoo_kmdf.cat"; DestDir: "{app}\drivers"; Flags: ignoreversion
Source: "{#SourceDir}\voodoo_test.cer"; DestDir: "{app}\drivers"; Flags: ignoreversion

; IDD 2D display driver package
Source: "{#SourceDir}\voodoo_idd.dll"; DestDir: "{app}\drivers"; Flags: ignoreversion
Source: "{#SourceDir}\voodoo_idd.inf"; DestDir: "{app}\drivers"; Flags: ignoreversion
Source: "{#SourceDir}\voodoo_idd.cat"; DestDir: "{app}\drivers"; Flags: ignoreversion

; Glide 2.x DLLs — Voodoo4/5 (64-bit -> System32, 32-bit -> SysWOW64)
Source: "{#SourceDir}\glide2x\voodoo45\x64\glide2x.dll"; DestDir: "{sys}"; Check: IsVoodoo45OrDefault; Flags: ignoreversion
Source: "{#SourceDir}\glide2x\voodoo45\x86\glide2x.dll"; DestDir: "{syswow64}"; Check: IsVoodoo45OrDefault; Flags: ignoreversion

; Glide 2.x DLLs — Voodoo Banshee / Voodoo3 (64-bit -> System32, 32-bit -> SysWOW64)
Source: "{#SourceDir}\glide2x\voodoo3\x64\glide2x.dll"; DestDir: "{sys}"; Check: IsVoodoo3Only; Flags: ignoreversion
Source: "{#SourceDir}\glide2x\voodoo3\x86\glide2x.dll"; DestDir: "{syswow64}"; Check: IsVoodoo3Only; Flags: ignoreversion

; Glide 3.x DLLs — Voodoo4/5 (64-bit -> System32, 32-bit -> SysWOW64)
Source: "{#SourceDir}\glide3x\voodoo45\x64\glide3x.dll"; DestDir: "{sys}"; Check: IsVoodoo45OrDefault; Flags: ignoreversion
Source: "{#SourceDir}\glide3x\voodoo45\x86\glide3x.dll"; DestDir: "{syswow64}"; Check: IsVoodoo45OrDefault; Flags: ignoreversion

; Glide 3.x DLLs — Voodoo Banshee / Voodoo3 (64-bit -> System32, 32-bit -> SysWOW64)
Source: "{#SourceDir}\glide3x\voodoo3\x64\glide3x.dll"; DestDir: "{sys}"; Check: IsVoodoo3Only; Flags: ignoreversion
Source: "{#SourceDir}\glide3x\voodoo3\x86\glide3x.dll"; DestDir: "{syswow64}"; Check: IsVoodoo3Only; Flags: ignoreversion

[Run]
; Trust the test-signing certificate so pnputil accepts the test-signed drivers
Filename: "{sys}\certutil.exe"; Parameters: "-addstore -f Root ""{app}\drivers\voodoo_test.cer"""; StatusMsg: "Installing driver signing certificate (Root)..."; Flags: runhidden waituntilterminated
Filename: "{sys}\certutil.exe"; Parameters: "-addstore -f TrustedPublisher ""{app}\drivers\voodoo_test.cer"""; StatusMsg: "Installing driver signing certificate (TrustedPublisher)..."; Flags: runhidden waituntilterminated

; Install KMDF driver only if a supported 3dfx PCI/AGP device (VEN_121A) is present
Filename: "{sys}\pnputil.exe"; Parameters: "/add-driver ""{app}\drivers\voodoo_kmdf.inf"" /install"; Check: Has3dfxDevice; StatusMsg: "Installing Voodoo KMDF kernel driver..."; Flags: runhidden waituntilterminated

; Install IDD 2D display driver (binds to VOODOO\Display created by voodoo_kmdf)
Filename: "{sys}\pnputil.exe"; Parameters: "/add-driver ""{app}\drivers\voodoo_idd.inf"" /install"; StatusMsg: "Installing Voodoo IDD 2D display driver..."; Flags: runhidden waituntilterminated

[UninstallRun]
; Remove IDD and KMDF drivers from the Windows Driver Store (locale-independent)
Filename: "{sys}\WindowsPowerShell\v1.0\powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -Command ""Get-WindowsDriver -Online | Where-Object {{ $_.OriginalFileName -match 'voodoo_(idd|kmdf)\.inf$' } | Sort-Object OriginalFileName | ForEach-Object {{ pnputil /delete-driver $_.Driver /uninstall /force }"""; RunOnceId: "UninstallVoodooDrivers"; Flags: runhidden waituntilterminated

[Code]
var
  DetectedVoodoo3: Boolean;
  DetectedVoodoo45: Boolean;
  DeviceScanDone: Boolean;

procedure ScanFor3dfxDevices;
var
  SubKeys: TArrayOfString;
  I: Integer;
  KeyUpper: String;
begin
  if DeviceScanDone then
    Exit;

  DeviceScanDone := True;
  DetectedVoodoo3 := False;
  DetectedVoodoo45 := False;

  if RegGetSubkeyNames(HKLM, 'SYSTEM\CurrentControlSet\Enum\PCI', SubKeys) then
  begin
    for I := 0 to GetArrayLength(SubKeys) - 1 do
    begin
      KeyUpper := Uppercase(SubKeys[I]);
      if (Pos('VEN_121A&DEV_0003', KeyUpper) > 0) or
         (Pos('VEN_121A&DEV_0005', KeyUpper) > 0) then
        DetectedVoodoo3 := True
      else if (Pos('VEN_121A&DEV_0009', KeyUpper) > 0) or
              (Pos('VEN_121A&DEV_000B', KeyUpper) > 0) then
        DetectedVoodoo45 := True;
    end;
  end;
end;

function Has3dfxDevice: Boolean;
begin
  ScanFor3dfxDevices;
  Result := DetectedVoodoo3 or DetectedVoodoo45;
end;

function IsVoodoo3Only: Boolean;
begin
  ScanFor3dfxDevices;
  Result := DetectedVoodoo3 and (not DetectedVoodoo45);
end;

function IsVoodoo45OrDefault: Boolean;
begin
  Result := not IsVoodoo3Only;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and (not Has3dfxDevice) then
  begin
    SuppressibleMsgBox(
      'No 3dfx Voodoo Banshee / 3 / 4 / 5 PCI/AGP device (VEN_121A) was detected on this system.' + #13#10 +
      'The KMDF driver files were copied to "' + ExpandConstant('{app}\drivers') + '", but pnputil installation was skipped.',
      mbInformation, MB_OK, IDOK);
  end;
end;

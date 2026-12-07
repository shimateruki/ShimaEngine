param(
    [Parameter(Mandatory = $true)][string]$StagingDirectory,
    [Parameter(Mandatory = $true)][string]$PackageName,
    [Parameter(Mandatory = $true)][string]$ZipPath,
    [ValidateRange(0, 9223372036854775807)][long]$SizeLimitBytes = 0,
    [string]$RequiredFilesManifest = '',
    [string]$ErrorReportPath = ''
)

# 担当：一時提出フォルダーを正規名で圧縮し、容量・構成・内容の一致を確認する。
# 正式ZIPへの移動と既存版の退避は ExecutablePackageWindow.Packaging.cpp が担当する。
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$utf8 = [System.Text.UTF8Encoding]::new($false, $true)
$pathComparison = [System.StringComparison]::OrdinalIgnoreCase
$zipCreated = $false
$outputPath = ''
$diagnosticPath = ''

# 比較はバイナリのまま行い、大きな動画や素材もメモリに展開しない。
function Get-StreamSha256([System.IO.Stream]$Stream) {
    $hash = [System.Security.Cryptography.SHA256]::Create()
    try {
        return [System.Convert]::ToBase64String($hash.ComputeHash($Stream))
    } finally {
        $hash.Dispose()
    }
}

try {
    # 呼び出し元が PowerShell 7 でも、起動した Windows PowerShell の標準モジュールを使います。
    Import-Module -Name ([IO.Path]::Combine($PSHOME, 'Modules', 'Microsoft.PowerShell.Utility', 'Microsoft.PowerShell.Utility.psd1'))
    $outputPath = [System.IO.Path]::GetFullPath($ZipPath)
    $staging = Get-Item -LiteralPath $StagingDirectory -Force

    # リンクを起点にすると、パッケージ外のファイルまで収集できてしまう。
    if ($staging -isnot [System.IO.DirectoryInfo] -or
        ($staging.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw '検証対象の一時フォルダーを確認できません。'
    }

    $directoryPrefix = $staging.FullName.TrimEnd('\', '/') + [System.IO.Path]::DirectorySeparatorChar
    # ZIPの出力先を収集対象から分離し、圧縮中に自身を読み込まない。
    if ($outputPath.StartsWith($directoryPrefix, $pathComparison)) {
        throw 'ZIP出力先は一時フォルダーの外に指定してください。'
    }

    # エラー記録はZIPや圧縮対象と重ならない場所でだけ作成できる。
    if ($ErrorReportPath) {
        $candidate = [System.IO.Path]::GetFullPath($ErrorReportPath)
        if ($candidate.Equals($outputPath, $pathComparison) -or
            $candidate.StartsWith($directoryPrefix, $pathComparison)) {
            throw 'エラー記録の出力先をZIPと一時フォルダーから分離してください。'
        }
        $diagnosticPath = $candidate
    }

    # ZIPの最上位には作業名ではなく、Windowsで使える正式なフォルダー名を一つ置く。
    if ([string]::IsNullOrWhiteSpace($PackageName) -or $PackageName.EndsWith('.') -or
        $PackageName.EndsWith(' ') -or $PackageName.IndexOfAny([System.IO.Path]::GetInvalidFileNameChars()) -ge 0) {
        throw 'ZIP内のパッケージ名に使えない文字が含まれています。'
    }

    # ファイルを一度だけ収集する。隠しファイルも含め、リンクは処理を打ち切る。
    $files = [System.Collections.Generic.Dictionary[string,System.IO.FileInfo]]::new([System.StringComparer]::Ordinal)
    $uniqueOnDisk = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
    $pending = [System.Collections.Generic.Stack[System.IO.DirectoryInfo]]::new()
    $pending.Push($staging)
    while ($pending.Count -gt 0) {
        $directory = $pending.Pop()
        foreach ($entry in $directory.EnumerateFileSystemInfos()) {
            # リンク先には進まず、意図しない素材の同梱を防ぐ。
            if ($entry.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
                throw "リンクを含む一時フォルダーは圧縮できません。対象は $($entry.FullName)"
            }

            # ディレクトリは探索に回し、ZIPエントリとしては通常ファイルを登録する。
            if ($entry -is [System.IO.DirectoryInfo]) {
                $pending.Push($entry)
            } else {
                $relative = $entry.FullName.Substring($directoryPrefix.Length).Replace('\', '/')
                $name = "$PackageName/$relative"
                # Windowsへ解凍した時点で上書きが起こる名前の重複も検出する。
                if (-not $uniqueOnDisk.Add($name)) {
                    throw "ZIP内でファイル名が重複しています。対象は $name"
                }
                $files.Add($name, $entry)
            }
        }
    }

    # 空のZIPを作って正常終了にしない。必須項目も圧縮を始める前に確認する。
    if ($files.Count -eq 0) {
        throw '圧縮するファイルが一時フォルダーにありません。'
    }

    if ($RequiredFilesManifest) {
        $manifestPath = [System.IO.Path]::GetFullPath($RequiredFilesManifest)
        # 検証指示のファイルは提出物に混ぜず、ツールからの入力としてだけ扱う。
        if ($manifestPath.StartsWith($directoryPrefix, $pathComparison)) {
            throw '必須ファイル一覧は一時フォルダーの外に指定してください。'
        }

        foreach ($line in [System.IO.File]::ReadLines($manifestPath, $utf8)) {
            # 空行は許容し、それ以外の行は一時フォルダー相対のファイル名として扱う。
            if ([string]::IsNullOrWhiteSpace($line)) {
                continue
            }
            $relative = $line.Replace('\', '/')
            $segments = $relative.Split('/')
            if ($segments -contains '' -or $segments -contains '.' -or
                $segments -contains '..' -or $relative.IndexOf(':') -ge 0) {
                throw "必須ファイル一覧の相対パスが無効です。対象は $line"
            }

            if (-not $files.ContainsKey("$PackageName/$relative")) {
                throw "必須ファイルが一時フォルダーにありません。対象は $relative"
            }
        }
    }

    Add-Type -AssemblyName System.IO.Compression

    # 新規作成だけを許可し、呼び出し側の退避中ZIPに上書きしない。
    $zipOutput = [System.IO.File]::Open($outputPath, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
    $zipCreated = $true
    try {
        # ZIPの名前が他の解凍ソフトでもUTF-8と分かるよう、標準のエンコーディングを渡します。
        $archive = [System.IO.Compression.ZipArchive]::new($zipOutput, [System.IO.Compression.ZipArchiveMode]::Create, $true, [System.Text.Encoding]::UTF8)
        try {
            foreach ($name in $files.Keys) {
                $file = $files[$name]
                $zipEntry = $archive.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
                $modified = $file.LastWriteTime
                # 古いタイムスタンプはZIPの表現範囲に収まらないので、既定の日時を使う。
                if ($modified.Year -ge 1980 -and $modified.Year -le 2107) {
                    $zipEntry.LastWriteTime = [System.DateTimeOffset]$modified
                }
                $source = $file.OpenRead()
                try {
                    $entryStream = $zipEntry.Open()
                    try {
                        $source.CopyTo($entryStream)
                    } finally {
                        $entryStream.Dispose()
                    }
                } finally {
                    $source.Dispose()
                }
            }
        } finally {
            $archive.Dispose()
        }
    } finally {
        $zipOutput.Dispose()
    }

    # ZIPを閉じて中央ディレクトリを確定させてから、実際の圧縮後サイズを比較する。
    $zipSize = [System.IO.FileInfo]::new($outputPath).Length
    if ($SizeLimitBytes -gt 0 -and $zipSize -gt $SizeLimitBytes) {
        throw "ZIPの容量上限を超えました。実測: $zipSize バイト、上限: $SizeLimitBytes バイト。"
    }

    # 作成したZIPを開き直し、各ファイルの名前・長さ・内容を元の一時出力と照合する。
    $verified = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
    $zipInput = [System.IO.File]::OpenRead($outputPath)
    try {
        $archive = [System.IO.Compression.ZipArchive]::new($zipInput, [System.IO.Compression.ZipArchiveMode]::Read, $true, [System.Text.Encoding]::UTF8)
        try {
            foreach ($zipEntry in $archive.Entries) {
                $name = $zipEntry.FullName
                if (-not $files.ContainsKey($name) -or -not $verified.Add($name)) {
                    throw "ZIP内に想定外のファイルがあります。対象は $name"
                }

                $source = $files[$name].OpenRead()
                try {
                    if ($zipEntry.Length -ne $source.Length) {
                        throw "ZIP内のファイルサイズが一致しません。対象は $name"
                    }
                    $entryStream = $zipEntry.Open()
                    try {
                        if ((Get-StreamSha256 $entryStream) -cne (Get-StreamSha256 $source)) {
                            throw "ZIP内のファイル内容が一致しません。対象は $name"
                        }
                    } finally {
                        $entryStream.Dispose()
                    }
                } finally {
                    $source.Dispose()
                }
            }
        } finally {
            $archive.Dispose()
        }
    } finally {
        $zipInput.Dispose()
    }

    # 範囲外のファイルがなくても件数が違えば、欠落したファイルがある。
    if ($verified.Count -ne $files.Count) {
        throw "ZIP内のファイル数が一致しません。実測: $($verified.Count) 件、予定: $($files.Count) 件。"
    }
} catch {
    $message = "ZIPの作成・検証に失敗しました。$($_.Exception.Message)"
    # 作成済みの一時ZIPだけを片付け、呼び出し前からあるZIPは保持する。
    if ($zipCreated) {
        try {
            [System.IO.File]::Delete($outputPath)
        } catch {
            $message += " 一時ZIPの削除にも失敗しました。対象は $outputPath"
        }
    }

    if ($diagnosticPath) {
        try {
            # 別処理が作った記録を上書きしない。呼び出し側は試行ごとに固有名を使う。
            $report = [System.IO.File]::Open($diagnosticPath, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write, [System.IO.FileShare]::None)
            try {
                $bytes = $utf8.GetBytes($message + [System.Environment]::NewLine)
                $report.Write($bytes, 0, $bytes.Length)
            } finally {
                $report.Dispose()
            }
        } catch {
            $message += " エラー記録を書き込めません。対象は $diagnosticPath"
        }
    }

    [System.Console]::Error.WriteLine($message)
    exit 1
}
exit 0

# 提出用のコピーにある指定済み3D用PNGだけを縮小し、元のResourcesには書き込みません。
param(
    [Parameter(Mandatory = $true)][string]$ProjectRoot,
    [Parameter(Mandatory = $true)][string]$RuntimeDirectory,
    [string]$PackagedProjectDirectory = '',
    [switch]$AllowSourceDds,
    [Parameter(Mandatory = $true)][string]$TextureListPath,
    [Parameter(Mandatory = $true)][int]$MaxEdge,
    [Parameter(Mandatory = $true)][string]$WorkDirectory,
    [Parameter(Mandatory = $true)][string]$ReportPath,
    [Parameter(Mandatory = $true)][string]$ErrorReportPath
)

$ErrorActionPreference = 'Stop'
$Utf8 = New-Object System.Text.UTF8Encoding($false, $true)

function Get-FullPath([string]$Path) {
    # 既定の作業ディレクトリに依存せず、呼び出し側が確定した場所だけを扱います。
    if (-not [IO.Path]::IsPathRooted($Path)) {
        throw "絶対パスを指定してください: $Path"
    }
    return [IO.Path]::GetFullPath($Path)
}

function Assert-PlainPath([string]$Path) {
    # ファイル自身に加え、参照先を切り替えられる再解析ポイントが親にないことも確認します。
    $current = $Path
    while ($current) {
        $attrs = [IO.File]::GetAttributes($current)
        if (($attrs -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "再解析ポイントは使用できません: $current"
        }
        $current = [IO.Path]::GetDirectoryName($current)
    }
}

function Get-PlainDirectory([string]$Path) {
    $full = Get-FullPath $Path
    # 存在しない場所やファイルを作業フォルダーとして受け付けません。
    if (-not [IO.Directory]::Exists($full)) {
        throw "フォルダーが見つかりません: $full"
    }
    Assert-PlainPath $full
    return $full
}

function Get-PlainFile([string]$Path) {
    $full = Get-FullPath $Path
    # 縮小一覧で指定した画像が出力セットに入っていない場合は、誤った配布を止めます。
    if (-not [IO.File]::Exists($full)) {
        throw "ファイルが見つかりません: $full"
    }
    Assert-PlainPath $full
    return $full
}

function Get-NewFilePath([string]$Path) {
    $full = Get-FullPath $Path
    $null = Get-PlainDirectory ([IO.Path]::GetDirectoryName($full))
    # レポート用の新規パスを既存ファイルへの上書きに使用しません。
    if (Test-Path -LiteralPath $full) {
        throw "出力先がすでに存在します: $full"
    }
    return $full
}

function Convert-RelativeTexturePath([string]$Path) {
    $relative = $Path.Replace('\', '/')
    $segments = $relative.Split('/')
    # 3Dモデル用PNGだけを指定できるようにし、UI・動画・絶対パスは選別対象から外します。
    if ($segments.Length -lt 3 -or $segments[0] -ine '3DModel' -or [IO.Path]::GetExtension($relative) -ine '.png') {
        throw "Resources相対の3DModel内PNGを指定してください: $Path"
    }
    foreach ($segment in $segments) {
        # Windowsで別名への解決や上位への移動になる成分は、ファイルを探す前に拒否します。
        if ([string]::IsNullOrEmpty($segment) -or $segment -in @('.', '..') -or
            $segment.EndsWith('.') -or $segment.EndsWith(' ') -or
            $segment.IndexOfAny([IO.Path]::GetInvalidFileNameChars()) -ge 0 -or
            $segment -match '^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\.|$)') {
            throw "画像パスに使用できない名前が含まれています: $Path"
        }
    }
    return $relative
}

function Read-BigEndianUInt32([byte[]]$Bytes, [int]$Offset) {
    return [uint32](([uint64]$Bytes[$Offset] -shl 24) + ([uint64]$Bytes[$Offset + 1] -shl 16) +
        ([uint64]$Bytes[$Offset + 2] -shl 8) + $Bytes[$Offset + 3])
}

function Read-PngInfo([string]$Path, [bool]$RequireOpaqueRgb) {
    $stream = [IO.File]::OpenRead($Path)
    $reader = New-Object IO.BinaryReader($stream)
    try {
        $signature = $reader.ReadBytes(8)
        if ([BitConverter]::ToString($signature) -ne '89-50-4E-47-0D-0A-1A-0A') {
            throw "PNGの署名が不正です: $Path"
        }

        $width = 0
        $height = 0
        $hasPixels = $false
        $hasEnd = $false
        while ($stream.Position -lt $stream.Length) {
            $chunk = $reader.ReadBytes(8)
            # 長さ・種別・CRCが収まらないチャンクは、画像の縮小や出力に使いません。
            if ($chunk.Length -ne 8) {
                throw "PNGのチャンクヘッダーが不完全です: $Path"
            }
            $length = Read-BigEndianUInt32 $chunk 0
            $type = [Text.Encoding]::ASCII.GetString($chunk, 4, 4)
            if ($stream.Length - $stream.Position -lt [long]$length + 4) {
                throw "PNGのチャンクが途中で切れています: $Path"
            }
            $next = $stream.Position + [long]$length + 4

            # IHDRで入力形式とサイズを確認し、色形式を黙って変えるケースを回避します。
            if ($width -eq 0) {
                if ($type -cne 'IHDR' -or $length -ne 13) {
                    throw "PNGの先頭チャンクがIHDRではありません: $Path"
                }
                $header = $reader.ReadBytes(13)
                $width = Read-BigEndianUInt32 $header 0
                $height = Read-BigEndianUInt32 $header 4
                if ($width -eq 0 -or $height -eq 0 -or $header[8] -ne 8 -or
                    $header[9] -notin @(2, 6) -or ($RequireOpaqueRgb -and $header[9] -ne 2)) {
                    throw "縮小対象は8ビットの不透明RGB PNGに限ります: $Path"
                }
            } elseif ($type -ceq 'tRNS' -or $type -ceq 'acTL') {
                # RGB形式でも透明色やアニメーションを持つPNGは表示が変わるため処理しません。
                throw "透過色またはアニメーションを持つPNGは縮小できません: $Path"
            } elseif ($type -ceq 'IDAT') {
                $hasPixels = $true
            } elseif ($type -ceq 'IEND') {
                $hasEnd = $length -eq 0 -and $next -eq $stream.Length
                break
            }
            $stream.Position = $next
        }
        if (-not $hasPixels -or -not $hasEnd) {
            throw "PNGの画像データまたは終端が不完全です: $Path"
        }
        return [pscustomobject]@{ Width = $width; Height = $height }
    } finally {
        $reader.Dispose()
    }
}

$diagnostic = $null
try {
    # 呼び出し元が PowerShell 7 でも、起動した Windows PowerShell の標準モジュールを使います。
    Import-Module -Name ([IO.Path]::Combine($PSHOME, 'Modules', 'Microsoft.PowerShell.Utility', 'Microsoft.PowerShell.Utility.psd1'))
    $diagnostic = Get-NewFilePath $ErrorReportPath
    $report = Get-NewFilePath $ReportPath
    if ($report -ieq $diagnostic) {
        throw 'レポートとエラー出力は別のパスを指定してください。'
    }

    # 解像度の指定ミスを先に止め、元サイズより大きい画像を生成しないようにします。
    if ($MaxEdge -lt 1 -or $MaxEdge -gt 16384) {
        throw '長辺上限は1～16384ピクセルの範囲で指定してください。'
    }
    $project = Get-PlainDirectory $ProjectRoot
    $runtime = Get-PlainDirectory $RuntimeDirectory
    $converter = Get-PlainFile ([IO.Path]::Combine($project, 'Resources', 'tools', 'Texconv.exe'))
    $resourceRoots = @((Get-PlainDirectory ([IO.Path]::Combine($runtime, 'Resources'))))
    if ($PackagedProjectDirectory) {
        # 提出形式の両セットには、同じ元画像から作った同じ縮小結果を入れます。
        $projectCopy = Get-PlainDirectory $PackagedProjectDirectory
        $resourceRoots += Get-PlainDirectory ([IO.Path]::Combine($projectCopy, 'Resources'))
    }
    $sourceResources = [IO.Path]::Combine($project, 'Resources')
    if ($resourceRoots -icontains $sourceResources -or
        ($resourceRoots | Select-Object -Unique).Count -ne $resourceRoots.Count) {
        throw '元のResourcesや重複する出力フォルダーは指定できません。'
    }

    $scratch = Get-FullPath $WorkDirectory
    $null = Get-PlainDirectory ([IO.Path]::GetDirectoryName($scratch))
    if (Test-Path -LiteralPath $scratch) {
        # 変換途中のファイルを前回の出力と混ぜず、今回作る場所だけに書き込みます。
        throw "画像変換の一時フォルダーがすでに存在します: $scratch"
    }
    foreach ($root in @($sourceResources) + $resourceRoots) {
        if ($scratch -ieq $root -or $scratch.StartsWith($root.TrimEnd('\', '/') + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Resourcesの中を変換用の一時フォルダーに指定できません。'
        }
    }
    $null = [IO.Directory]::CreateDirectory($scratch)

    $list = Get-PlainFile $TextureListPath
    $entries = New-Object 'System.Collections.Generic.List[object]'
    $seen = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($line in [IO.File]::ReadAllLines($list, $Utf8)) {
        $text = $line.Trim()
        # 空行は無視し、同じファイルを複数回変換しません。
        if (-not $text) {
            continue
        }
        $relative = Convert-RelativeTexturePath $text
        if (-not $seen.Add($relative)) {
            continue
        }

        $windowsPath = $relative.Replace('/', '\')
        $targets = @()
        foreach ($root in @($sourceResources) + $resourceRoots) {
            $image = [IO.Path]::Combine($root, $windowsPath)
            # DDSが優先される画像を別のサイズへ変換すると、構成ごとに読み込む画像が変わります。
            # 軽量提出では、出力両側からDDSを除いた場合だけ元のDDSを残したまま変換できます。
            if (($root -ine $sourceResources -or -not $AllowSourceDds) -and
                (Test-Path -LiteralPath ([IO.Path]::ChangeExtension($image, '.dds')))) {
                throw "同名DDSがある画像は縮小できません: $relative"
            }
            if ($root -ine $sourceResources) {
                $targets += Get-PlainFile $image
            }
        }

        $hash = (Get-FileHash -LiteralPath $targets[0] -Algorithm SHA256).Hash
        foreach ($target in $targets) {
            # コピー間で内容が異なる場合、片方の入力で両方を上書きしません。
            if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -cne $hash) {
                throw "実行用とprojectの画像が一致しません: $relative"
            }
        }

        $size = Read-PngInfo $targets[0] $true
        $bytes = [IO.FileInfo]::new($targets[0]).Length
        $edge = [Math]::Max($size.Width, $size.Height)
        $record = [ordered]@{
            path = $relative
            status = 'kept_within_limit'
            beforeWidth = $size.Width
            beforeHeight = $size.Height
            afterWidth = $size.Width
            afterHeight = $size.Height
            beforeBytes = $bytes
            afterBytes = $bytes
            copies = $targets.Count
        }
        $generated = $null
        if ($edge -gt $MaxEdge) {
            # 縦横を同じ比率で縮め、極端に細い画像でも1ピクセルを維持します。
            $width = [int][Math]::Max(1, [Math]::Round($size.Width * [double]$MaxEdge / $edge))
            $height = [int][Math]::Max(1, [Math]::Round($size.Height * [double]$MaxEdge / $edge))
            $convertedDirectory = [IO.Path]::Combine($scratch, [string]$entries.Count)
            $null = [IO.Directory]::CreateDirectory($convertedDirectory)
            $conversionLog = (& $converter -nologo -y -m 1 -ft png -f R8G8B8A8_UNORM -w $width -h $height -if FANT -o $convertedDirectory -- $targets[0] | Out-String)
            $candidate = [IO.Path]::Combine($convertedDirectory, [IO.Path]::GetFileName($targets[0]))
            # 変換に失敗した場合は、縮小前のファイルを複製したまま処理を止めます。
            if ($LASTEXITCODE -ne 0 -or -not [IO.File]::Exists($candidate)) {
                throw "PNGを縮小できません: $relative $conversionLog"
            }
            $converted = Read-PngInfo $candidate $false
            if ($converted.Width -ne $width -or $converted.Height -ne $height) {
                throw "縮小後の解像度が指定値と一致しません: $relative"
            }
            $convertedBytes = [IO.FileInfo]::new($candidate).Length
            if ($convertedBytes -lt $bytes) {
                # 容量が減ったことを確認できた画像だけ、すべての入力検証後に反映します。
                $generated = $candidate
                $record.status = 'resized'
                $record.afterWidth = $width
                $record.afterHeight = $height
                $record.afterBytes = $convertedBytes
            } else {
                $record.status = 'kept_no_savings'
            }
        }
        $entries.Add([pscustomobject]@{ Record = $record; Targets = $targets; Generated = $generated })
    }

    if ($entries.Count -eq 0) {
        throw '縮小する3D用PNGを1つ以上指定してください。'
    }
    foreach ($entry in $entries) {
        # 縮小が必要な全画像を準備できた時点で、検証済みの出力コピーだけを入れ替えます。
        if ($entry.Generated) {
            $hash = (Get-FileHash -LiteralPath $entry.Generated -Algorithm SHA256).Hash
            foreach ($target in $entry.Targets) {
                Assert-PlainPath $target
                [IO.File]::Copy($entry.Generated, $target, $true)
                if ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -cne $hash) {
                    throw "縮小画像の反映を確認できません: $target"
                }
            }
        }
    }
    $records = @($entries | ForEach-Object { $_.Record })
    $data = [ordered]@{
        maxEdge = $MaxEdge
        resizedCount = @($records | Where-Object { $_.status -eq 'resized' }).Count
        textures = $records
    }
    [IO.File]::WriteAllText($report, (ConvertTo-Json -InputObject $data -Depth 6), $Utf8)
    exit 0
} catch {
    $message = $_.Exception.Message
    if ($diagnostic) {
        [IO.File]::WriteAllText($diagnostic, $message, $Utf8)
    }
    [Console]::Error.WriteLine($message)
    exit 1
}


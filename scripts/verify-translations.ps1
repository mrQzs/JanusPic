param(
    [string]$TsPath = ""
)

$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot

if (-not $TsPath) {
    $TsPath = Join-Path $repositoryRoot 'translations\januspic_en_US.ts'
}
$TsPath = (Resolve-Path -LiteralPath $TsPath).Path

$rawCatalog = Get-Content -LiteralPath $TsPath -Raw -Encoding UTF8
[xml]$catalog = $rawCatalog
if ($catalog.TS.language -ne 'en_US' -or $catalog.TS.sourcelanguage -ne 'zh_CN') {
    throw "Unexpected catalog languages in '$TsPath'."
}

function Token-Signature([string]$Text, [string]$Pattern) {
    $tokens = [regex]::Matches($Text, $Pattern) |
        ForEach-Object Value | Sort-Object
    return [string]::Join([char]0x1f, @($tokens))
}

function Message-Source([System.Xml.XmlElement]$Message) {
    if ($Message.HasAttribute('id')) { return $Message.GetAttribute('id') }
    $source = $Message.SelectSingleNode('source')
    if ($source) { return $source.InnerText }
    return ''
}

$checks = [ordered]@{
    'Qt placeholders' = '%(?:L\d+|\d+|n)'
    'HTML tags'       = '</?[A-Za-z][^>]*>'
    'brace tokens'    = '\{[A-Za-z0-9_.-]+\}'
    'CLI options'     = '(?<![A-Za-z0-9_-])--[A-Za-z][A-Za-z0-9-]*'
}
$failures = [System.Collections.Generic.List[string]]::new()
$messages = @($catalog.SelectNodes('//message'))
if ($messages.Count -lt 1000) {
    $failures.Add("catalog unexpectedly contains only $($messages.Count) messages")
}
if ($rawCatalog -match '(?s)<message\s+id="[^"]*(?:\r?\n)[^"]*"') {
    $failures.Add('translation IDs must not contain raw line breaks; use a placeholder')
}

foreach ($message in $messages) {
    $source = Message-Source $message
    $translation = $message.SelectSingleNode('translation')
    $label = if ($source.Length -gt 70) { $source.Substring(0, 70) + '...' } else { $source }
    if (-not $translation) {
        $failures.Add("missing translation node: $label")
        continue
    }
    if ($translation.GetAttribute('type') -in @('unfinished', 'obsolete', 'vanished')) {
        $failures.Add("non-release translation ($($translation.GetAttribute('type'))): $label")
        continue
    }

    $variants = @($translation.SelectNodes('numerusform'))
    if ($variants.Count -eq 0) { $variants = @($translation) }
    foreach ($variant in $variants) {
        $translated = $variant.InnerText
        if ([string]::IsNullOrWhiteSpace($translated)) {
            $failures.Add("empty translation: $label")
            continue
        }
        if ($translated -match '[\u3400-\u4DBF\u4E00-\u9FFF\uF900-\uFAFF]') {
            $failures.Add("Chinese text remains in English translation: $label")
        }
        foreach ($check in $checks.GetEnumerator()) {
            if ((Token-Signature $source $check.Value) -ne
                (Token-Signature $translated $check.Value)) {
                $failures.Add("$($check.Key) differ: $label")
            }
        }
    }
}

# Lock high-frequency product terminology.  A catalog can be structurally
# complete while still containing a contextually wrong machine translation
# (for example, the file operation "Move" becoming "Mobile").
$requiredTranslations = [ordered]@{
    '文件'       = 'File'
    '图片'       = 'Images'
    '主题'       = 'Theme'
    '适应窗口'   = 'Fit to Window'
    '黑白'       = 'Black & White'
    '棕褐'       = 'Sepia'
    '暖色'       = 'Warm'
    '冷色'       = 'Cool'
    '高对比'     = 'High Contrast'
    '反相'       = 'Invert'
}
foreach ($term in $requiredTranslations.GetEnumerator()) {
    $matches = @($messages | Where-Object {
        (Message-Source $_) -ceq $term.Key
    })
    if ($matches.Count -eq 0) {
        $failures.Add("required glossary entry is missing: $($term.Key)")
        continue
    }
    foreach ($message in $matches) {
        $actual = $message.SelectSingleNode('translation').InnerText
        if ($actual -cne $term.Value) {
            $failures.Add(
                "glossary mismatch: $($term.Key) => '$actual' (expected '$($term.Value)')")
        }
    }
}

# QStringLiteral is deliberately reserved for language-neutral data.  A CJK
# literal here bypasses lupdate, so catch it at release time.  Intentional
# Chinese parsing data must use an explicit QString::fromUtf8 conversion.
$sourceDirectories = @('app', 'base', 'core', 'plugin-sdk', 'ui-kit', 'ui', 'plugins')
$cjkLiteral = [regex]::new(
    'QStringLiteral\(\s*((?:"(?:\\.|[^"])*"\s*)+)\)',
    [Text.RegularExpressions.RegexOptions]::Singleline)
foreach ($directory in $sourceDirectories) {
    $root = Join-Path $repositoryRoot $directory
    if (-not (Test-Path -LiteralPath $root -PathType Container)) { continue }
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File |
             Where-Object Extension -in '.cpp', '.h') {
        $content = Get-Content -LiteralPath $file.FullName -Raw -Encoding UTF8
        foreach ($match in $cjkLiteral.Matches($content)) {
            if ($match.Groups[1].Value -notmatch
                '[\u3400-\u4DBF\u4E00-\u9FFF\uF900-\uFAFF]') { continue }
            $line = [regex]::Matches(
                $content.Substring(0, $match.Index), '\r?\n').Count + 1
            $relative = [IO.Path]::GetRelativePath($repositoryRoot,
                                                   $file.FullName)
            $failures.Add("untranslated CJK QStringLiteral: ${relative}:$line")
        }
    }
}

if ($failures.Count -gt 0) {
    $preview = $failures | Select-Object -First 30 | ForEach-Object { "  - $_" }
    $suffix = if ($failures.Count -gt 30) {
        "`n  ... and $($failures.Count - 30) more"
    } else { '' }
    throw "Translation validation failed ($($failures.Count)):`n$($preview -join "`n")$suffix"
}

Write-Host "Translation catalog valid: $($messages.Count) complete en_US messages."

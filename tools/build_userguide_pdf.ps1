# Regenerates the User Guide PDF from README.md + guide markdown files:
# - README.md provides the structure and main content (between USERGUIDE:START/END markers)
# - Separate guide files in docs/mkdocs/guide/ provide detailed subsections with ### headers
# - The script assembles them, generates proper nested numbering (1.1, 1.2, 2.1, etc.),
#   and builds a multi-level TOC with clickable anchors and page numbers.
#
# One-time setup:
#   winget install --id JohnMacFarlane.Pandoc -e
#   winget install --id oschwartz10612.Poppler -e   (for pdftotext)
# Uses headless Microsoft Edge (already on Windows) for HTML→PDF rendering.
#
# Two-pass rendering: pass 1 with {{PAGE:id}} placeholders, pdftotext discovers
# real page numbers, pass 2 substitutes them. Contents page is regenerated with
# full nested TOC showing chapter.subsection numbers and their page numbers.

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$readme   = Join-Path $repoRoot "README.md"
$docsDir  = Join-Path $repoRoot "docs"
$guideDir = Join-Path (Join-Path $docsDir "mkdocs") "guide"
$refDir   = Join-Path (Join-Path $docsDir "mkdocs") "reference"
$mdSlice  = Join-Path $docsDir "_userguide_full.md"
$htmlOut  = Join-Path $docsDir "_userguide_full.html"
$cssFile  = Join-Path $docsDir "_userguide_full.css"
$passPdf  = Join-Path $docsDir "_userguide_pass.pdf"

foreach ($tool in @("pandoc", "pdftotext")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        Write-Error "$tool not found. One-time setup: winget install --id JohnMacFarlane.Pandoc -e ; winget install --id oschwartz10612.Poppler -e"
    }
}

$edge = Get-Command msedge -ErrorAction SilentlyContinue
if (-not $edge) {
    $candidates = @(
        "C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
        "C:\Program Files\Microsoft\Edge\Application\msedge.exe"
    )
    $found = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $found) {
        $found = Get-ChildItem -Path @(
            "C:\Program Files (x86)\Microsoft\EdgeCore",
            "C:\Program Files\Microsoft\EdgeCore",
            "C:\Program Files (x86)\Microsoft\Edge\Application",
            "C:\Program Files\Microsoft\Edge\Application"
        ) -Filter "msedge.exe" -Recurse -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
    }
    if (-not $found) { Write-Error "Microsoft Edge not found on this machine." }
    $edgePath = $found
} else {
    $edgePath = $edge.Source
}

$emdash = [char]0x2014
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)

# --- extract firmware version from README ----
$text = (Get-Content -Raw -Encoding UTF8 $readme) -replace "`r`n", "`n"
$verMatch = [regex]::Match($text, '\*\*(?:Beta|Release)\s+\W+\s*(v[\d.]+)\.\*\*')
if (-not $verMatch.Success) { Write-Error "Could not find the version in README's banner line (expects '**Beta — vX.Y.Z.**' or '**Release — vX.Y.Z.**')." }
$fwVersion = $verMatch.Groups[1].Value
$pdfName   = "QMX-Panadapter-UserGuide-$fwVersion.pdf"
$pdfOut    = Join-Path $docsDir $pdfName

Get-ChildItem -Path $docsDir -Filter "QMX-Panadapter-UserGuide-v*.pdf" -ErrorAction SilentlyContinue |
    Remove-Item -ErrorAction SilentlyContinue

# --- extract USERGUIDE markers from README ----
$startMarker = "<!-- USERGUIDE:START -->"
$endMarker   = "<!-- USERGUIDE:END -->"
$startIdx = $text.IndexOf($startMarker)
$endIdx   = $text.IndexOf($endMarker)
if ($startIdx -lt 0 -or $endIdx -lt 0 -or $endIdx -le $startIdx) {
    Write-Error "Could not find USERGUIDE:START / USERGUIDE:END markers in README.md"
}
$userGuidePart = $text.Substring($startIdx + $startMarker.Length, $endIdx - $startIdx - $startMarker.Length)
$appendixPart  = $text.Substring($endIdx + $endMarker.Length)

$userGuidePart = $userGuidePart -replace '(?m)^Prefer a single printable file\?.*$', ''

# --- fix repo-relative links ----
$repoBlobBase = "https://github.com/SteffenLav/qmx-panadapter/blob/main"
$repoTreeBase = "https://github.com/SteffenLav/qmx-panadapter/tree/main"
$fixLinks = {
    param($s)
    $s = $s -replace '\]\(docs/version-history\.md\)', "]($repoBlobBase/docs/version-history.md)"
    $s = $s -replace '\]\(docs/([^)]+\.png)\)', ']($1)'
    $s = $s -replace '\]\(tools/QMX-Panadapter%20flasher\)', "]($repoTreeBase/tools/QMX-Panadapter%20flasher)"
    return $s
}
$userGuidePart = & $fixLinks $userGuidePart
$appendixPart  = & $fixLinks $appendixPart

# --- admonitions -> blockquotes (TODO #364) ----
#
# The guide pages are written in Material for MkDocs' admonition syntax:
#
#     !!! warning "Use this button, not the top bar"
#         On the WSPR page the top bar's Band, Mode and BW are greyed out...
#
# Pandoc is handed the raw markdown with -f gfm, which has never heard of that
# syntax, so the marker, the quoted title AND any **bold** inside the indented
# block all survived verbatim into the printed page. The shipped v1.12.1 guide
# had 35 of them, reading like an editing mistake - and they land on exactly
# the sentences that matter most, because most of them are warnings.
#
# ⛔ The fix belongs HERE and not in the source. Those blocks render correctly
# as coloured boxes on the website and in the on-device Reader, and they are
# the house style there; rewriting them to plain paragraphs would break two
# outputs to fix a third.
#
# A blockquote is the honest equivalent in a printed document, and the CSS
# below already styles one. The type becomes the start of a bold first line
# ("Warning - Use this button..."), so a reader can still tell a caution from
# an aside.
#
# ⚠ The leading indent is PRESERVED, because an admonition can sit inside a
# list item (web-ui.md's relay warning does). Stripping it would silently pull
# the block out of its bullet.
function Convert-Admonitions([string]$md) {
    $lines = $md -split "`n"
    $out   = New-Object System.Collections.Generic.List[string]
    $i = 0
    while ($i -lt $lines.Count) {
        $m = [regex]::Match($lines[$i],
            '^(?<ind>[ \t]*)(?:!!!|\?\?\?\+?)\s+(?<type>[A-Za-z][\w-]*)(?:\s+"(?<title>[^"]*)")?\s*$')
        if (-not $m.Success) { $out.Add($lines[$i]); $i++; continue }

        $ind  = $m.Groups['ind'].Value
        $type = (Get-Culture).TextInfo.ToTitleCase($m.Groups['type'].Value.ToLower())

        # Body = every following line that is blank, or indented at least four
        # spaces deeper than the marker. The first line that is neither ends it.
        $body = New-Object System.Collections.Generic.List[string]
        $j = $i + 1
        while ($j -lt $lines.Count) {
            $bl = $lines[$j]
            if ($bl.Trim() -eq '')                 { $body.Add(''); $j++; continue }
            if ($bl.StartsWith($ind + '    '))     { $body.Add($bl.Substring($ind.Length + 4)); $j++; continue }
            break
        }
        while ($body.Count -gt 0 -and $body[$body.Count - 1] -eq '') { $body.RemoveAt($body.Count - 1) }

        $head = if ($m.Groups['title'].Success -and $m.Groups['title'].Value.Trim() -ne '') {
            "$type - $($m.Groups['title'].Value)"
        } else { $type }

        $out.Add("$ind> **$head**")
        if ($body.Count -gt 0) { $out.Add("$ind>") }
        foreach ($b in $body) {
            if ($b -eq '') { $out.Add("$ind>") } else { $out.Add("$ind> $b") }
        }
        $out.Add('')
        $i = $j
    }
    return ($out -join "`n")
}

# --- define chapters and their guide files ----
$chapters = @(
    @{ Id = "quick-guide";   Title = "Quick Guide";   Num = 1; GuideFile = $null;                                    Desc = "get on air in 10 minutes" },
    @{ Id = "panadapter";    Title = "Panadapter";     Num = 2; GuideFile = (Join-Path $guideDir "panadapter.md");    Desc = "spectrum, waterfall, zoom, touch-to-tune, S-meter, memory channels" },
    @{ Id = "audio";         Title = "Audio";          Num = 3; GuideFile = (Join-Path $guideDir "audio.md");        Desc = "binaural CW and panoramic split - the part that is not a picture" },
    @{ Id = "cw";            Title = "CW";             Num = 4; GuideFile = (Join-Path $guideDir "cw.md");          Desc = "the CW page - decode ticker, copilot hints, macro sets, and which audio path carries your sidetone" },
    @{ Id = "rtty";          Title = "RTTY";           Num = 5; GuideFile = (Join-Path $guideDir "rtty.md");        Desc = "the RTTY page - decode, Auto speed and shift, CQ/Answer/Exch/73, typed sending" },
    @{ Id = "webradio";      Title = "Web Radio";      Num = 6; GuideFile = (Join-Path $guideDir "webradio.md");    Desc = "an internet radio player on the Tab5, for when the bands are quiet" },
    @{ Id = "spots";         Title = "Live spots";     Num = 7; GuideFile = (Join-Path $guideDir "spots.md");        Desc = "POTA, RBN and DX cluster callsigns drawn on the spectrum" },
    @{ Id = "spot-map";      Title = "Spot map";       Num = 8; GuideFile = (Join-Path $guideDir "spot-map.md");     Desc = "who is hearing YOU - RBN, PSK Reporter and WSPR reports of your own signal, on a world map" },
    @{ Id = "web-ui";        Title = "Web UI";         Num = 9; GuideFile = (Join-Path $guideDir "web-ui.md");      Desc = "browser panadapter, file browser, config backup, remote power-cycle" },
    @{ Id = "web-dsp";       Title = "Web DSP";        Num = 10; GuideFile = (Join-Path $guideDir "web-dsp.md");     Desc = "noise reduction and auto-notch in the browser, at no cost to the Tab5" },
    @{ Id = "remote-access"; Title = "Remote Access"; Num = 11; GuideFile = (Join-Path $guideDir "remote-access.md"); Desc = "reaching the Tab5 from outside your home - Tailscale, WireGuard, and the TX interlock" },
    @{ Id = "web-api";       Title = "Web API";        Num = 12; GuideFile = (Join-Path $refDir "web-api.md");       Desc = "drive the radio from a script - every endpoint the browser page uses" },
    @{ Id = "rigctld";       Title = "Hamlib rigctld"; Num = 13; GuideFile = (Join-Path $refDir "rigctld.md");       Desc = "Hamlib NET rigctl on 4532 - point a logger at the Tab5, no cable, no driver" },
    @{ Id = "ft8-receive";   Title = "FT8 Receive";    Num = 14; GuideFile = (Join-Path $guideDir "ft8-rx.md");       Desc = "onboard decoder, decode list" },
    @{ Id = "ft8-transmit";  Title = "FT8 Transmit";   Num = 15; GuideFile = (Join-Path $guideDir "ft8-tx.md");       Desc = "reply, CQ-run, auto-QSO, ADIF logging" },
    @{ Id = "js8";           Title = "JS8";            Num = 16; GuideFile = (Join-Path $guideDir "js8.md");         Desc = "keyboard mode on the device - decode, free text, CQ" },
    @{ Id = "keyboard-modes"; Title = "Keyboard modes"; Num = 17; GuideFile = (Join-Path $guideDir "keyboard-modes.md"); Desc = "PSK31, PSK63, Olivia, NavTex, WeFax and SSTV on one page" },
    @{ Id = "activations"; Title = "Activations"; Num = 18; GuideFile = (Join-Path $guideDir "field-work.md"); Desc = "Self-spot, On air now, Places nearby and Spot alerts" },
    @{ Id = "wsjtx-udp"; Title = "WSJT-X UDP"; Num = 19; GuideFile = (Join-Path $guideDir "wsjtx-udp.md"); Desc = "send decodes and logged contacts to GridTracker, JTAlert and others" },
    @{ Id = "voice-recording"; Title = "Voice and recorder"; Num = 20; GuideFile = (Join-Path $guideDir "voice-recording.md"); Desc = "SSB voice messages and the receive recorder" },
    @{ Id = "time-sync";     Title = "Time sync";      Num = 21; GuideFile = (Join-Path $guideDir "time-sync.md");    Desc = "WiFi/SNTP, Tab5 RTC, POTA/offline use" },
    @{ Id = "settings";      Title = "Settings";       Num = 22; GuideFile = (Join-Path $guideDir "settings.md");     Desc = "every drawer control, group by group" },
    @{ Id = "wspr";          Title = "WSPR";           Num = 23; GuideFile = (Join-Path $guideDir "wspr.md");         Desc = "two-minute propagation beacon - where your signal actually goes" },
    @{ Id = "radio-menus";   Title = "Radio menus";    Num = 24; GuideFile = (Join-Path $guideDir "radio-menus.md");  Desc = "the QMX's own menu system on the Tab5 - the only way into a headless QMX+" },
    @{ Id = "usb-hub";       Title = "USB Hub, Mouse & Keyboard"; Num = 25; GuideFile = (Join-Path $guideDir "usb-hub.md"); Desc = "the QMX, a USB mouse and a USB keyboard on one port, and the order to connect them" },
    @{ Id = "troubleshooting"; Title = "Troubleshooting"; Num = 26; GuideFile = (Join-Path $refDir "troubleshooting.md"); Desc = "symptoms, causes and what to do" },
    @{ Id = "reference";     Title = "Reference";      Num = 27; GuideFile = $null;                                   Desc = "gestures, web API, hardware" }
)

$appendices = @(
    @{ Id = "build-from-source";  Title = "Build from source";  Letter = "A"; Desc = "" },
    @{ Id = "under-the-hood";     Title = "Under the hood";     Letter = "B"; Desc = "DSP, I/Q correction, quirks" },
    @{ Id = "roadmap";            Title = "Roadmap";            Letter = "C"; Desc = "" },
    @{ Id = "related-projects";   Title = "Related projects";   Letter = "D"; Desc = "" },
    @{ Id = "license";            Title = "License";            Letter = "E"; Desc = "" }
)

# --- number chapters and inject guide file content ----
$allSubsections = @{}  # Track subsections for TOC: $chapterId => @( @{Id, Num, Title}, ... )

foreach ($c in $chapters) {
    $numbered = "$($c.Num). $($c.Title)"
    $pattern  = "(?m)^## $([regex]::Escape($c.Title))$"

    # Replace chapter header
    $userGuidePart = [regex]::Replace($userGuidePart, $pattern, "## $numbered")
    $c.Numbered = $numbered

    # Inject guide file content if available
    if ($c.GuideFile -and (Test-Path $c.GuideFile)) {
        $guideContent = (Get-Content -Raw -Encoding UTF8 $c.GuideFile) -replace "`r`n", "`n"

        # Before anything else, so the heading passes below never see an
        # admonition's indented body (TODO #364).
        $guideContent = Convert-Admonitions $guideContent

        # Remove the top-level heading (# Title)
        $guideContent = $guideContent -replace '(?m)^# [^\n]+\n+', ''

        # Some guide pages are written with plain "## Section" headings and no
        # numbering (settings.md has 21 of them). Those would land at CHAPTER
        # level in the PDF and break the hierarchy, which is why such pages used
        # to be left out of the printable guide altogether - and why whole
        # features were missing from it. Normalise them here instead of
        # renumbering the source, because those headings are anchors: the
        # context-help table and the A-Z index both point at them by text, and
        # pack_manual.py fails the build if one moves.
        if ($guideContent -notmatch '(?m)^###\s+\d+\.\s') {
            $guideContent = [regex]::Replace($guideContent, '(?m)^###\s+', '#### ')
            $n = 0
            $guideContent = [regex]::Replace($guideContent, '(?m)^##\s+([^\n]+)$', {
                param($m)
                $script:n++
                "### $($script:n). $($m.Groups[1].Value)"
            })
        }

        # Extract and number subsections (### and #### both)
        $subsections = @()
        $currentSubNum = 0
        $guideContent = [regex]::Replace($guideContent, '(?m)^(###|####) (\d+)\. ([^\n]+)$', {
            param($match)
            $level = $match.Groups[1].Value
            $origNum = [int]$match.Groups[2].Value
            $title = $match.Groups[3].Value
            $subId = ($title.ToLower() -replace '[^a-z0-9]+', '-' -replace '^-|-$', '').Substring(0, [Math]::Min(40, ($title.ToLower() -replace '[^a-z0-9]+', '-' -replace '^-|-$', '').Length))

            if ($level -eq '###') {
                $currentSubNum = $origNum
                $subsections += @{ Num = $origNum; Title = $title; Id = $subId }
                "### $($c.Num).$origNum. $title"
            } else {
                # #### nested - number as C.S.N
                if ($subsections.Count -gt 0) {
                    if (-not ($subsections[-1].ContainsKey('Nested'))) {
                        $subsections[-1]['Nested'] = @()
                    }
                    $subsections[-1].Nested += @{ Num = $origNum; Title = $title; Id = "$subId" }
                }
                "#### $($c.Num).$currentSubNum.$origNum. $title"
            }
        })

        $allSubsections[$c.Id] = $subsections

        # Replace the WHOLE README section with the guide chapter.
        #
        # This used to insert the guide content after the heading and leave
        # README's own prose below it, so every topic was printed twice from
        # two sources that had drifted apart - the Live spots chapter said
        # "POTA, RBN and DX cluster" and then "Two sources feed the same
        # display" a few paragraphs later. README now carries only a short
        # lede per chapter, for people reading it on GitHub; the guide file is
        # the single source and it is what gets printed.
        $escaped = [regex]::Escape($numbered)
        $sectionRe = New-Object System.Text.RegularExpressions.Regex(
            "(?ms)^## $escaped\r?\n.*?(?=^## |\z)")
        if ($sectionRe.IsMatch($userGuidePart)) {
            $userGuidePart = $sectionRe.Replace($userGuidePart,
                "## $numbered`n`n$guideContent`n`n", 1)
        } else {
            Write-Error "PDF builder: no '## $numbered' section in README to attach $($c.Id) to."
        }
    }
}

foreach ($a in $appendices) {
    $numbered = "Appendix $($a.Letter) $emdash $($a.Title)"
    $pattern  = "(?m)^## $([regex]::Escape($a.Title))$"
    $appendixPart = [regex]::Replace($appendixPart, $pattern, "## $numbered")
    $a.Numbered = $numbered
}

# --- build nested TOC with chapter.subsection numbering ----
$tocLines = New-Object System.Collections.Generic.List[string]
$tocLines.Add('<div class="toc">')
$tocLines.Add('<div class="toc-section">Chapters</div>')

foreach ($c in $chapters) {
    $tocLines.Add("<div class=`"toc-row toc-chapter`"><a href=`"#$($c.Id)`">$($c.Numbered)</a><span class=`"toc-fill`"></span><span class=`"toc-page`">{{PAGE:$($c.Id)}}</span></div>")
    if ($c.Desc) { $tocLines.Add("<div class=`"toc-desc`">$($c.Desc)</div>") }

    # Add subsections if this chapter has guide content
    if ($allSubsections.ContainsKey($c.Id)) {
        foreach ($sub in $allSubsections[$c.Id]) {
            $subId = "$($c.Id)-$($sub.Id)"
            $tocLines.Add("<div class=`"toc-row toc-subsection`"><a href=`"#$subId`">$($c.Num).$($sub.Num). $($sub.Title)</a><span class=`"toc-fill`"></span><span class=`"toc-page`">{{PAGE:$subId}}</span></div>")

            # Add nested sub-subsections if they exist
            if ($sub.ContainsKey('Nested') -and $sub.Nested.Count -gt 0) {
                foreach ($nested in $sub.Nested) {
                    $nestedId = "$subId-$($nested.Id)"
                    $tocLines.Add("<div class=`"toc-row toc-subsubsection`"><a href=`"#$nestedId`">$($c.Num).$($sub.Num).$($nested.Num). $($nested.Title)</a><span class=`"toc-fill`"></span><span class=`"toc-page`">{{PAGE:$nestedId}}</span></div>")
                }
            }
        }
    }
}

$tocLines.Add('<div class="toc-section">Appendices</div>')
foreach ($a in $appendices) {
    $tocLines.Add("<div class=`"toc-row toc-chapter`"><a href=`"#$($a.Id)`">$($a.Numbered)</a><span class=`"toc-fill`"></span><span class=`"toc-page`">{{PAGE:$($a.Id)}}</span></div>")
    if ($a.Desc) { $tocLines.Add("<div class=`"toc-desc`">$($a.Desc)</div>") }
}
$tocLines.Add('</div>')
$tocHtml = [string]::Join("`n", $tocLines)

$contentsIdx = $userGuidePart.IndexOf("## Contents")
if ($contentsIdx -lt 0) { Write-Error "Could not find '## Contents' in README.md" }
$sepIdx = $userGuidePart.IndexOf("---", $contentsIdx)
if ($sepIdx -lt 0) { Write-Error "Could not find the '---' separator after Contents" }
$userGuidePart = $userGuidePart.Substring(0, $contentsIdx) + "## Contents`n`n$tocHtml`n`n" + $userGuidePart.Substring($sepIdx)

# --- title page + appendix divider ----
$titleBlock = @"
# QMX+ Panadapter $emdash User Guide ($fwVersion)

*By Steffen Lav (OZ1LAV). Generated from the project README $emdash for the live page, issues, and releases see https://github.com/SteffenLav/qmx-panadapter*

---

"@
$appendixDivider = @"

# Appendix $emdash Technical Reference

*The sections below are the remaining, more technical parts of the same project README (build instructions, internal design notes, roadmap) $emdash included here so the links above resolve, rather than dead-ending. Skip ahead if you only want operating instructions.*

"@
$fullDocTemplate = $titleBlock + $userGuidePart + $appendixDivider + $appendixPart

# --- print-friendly CSS ----
$css = @"
@page {
  size: A4;
  margin: 24mm 18mm 22mm 18mm;
  @bottom-center { content: counter(page); font-size: 9pt; color: #999; }
}
body { font-family: -apple-system, Segoe UI, Helvetica, Arial, sans-serif; max-width: 900px; margin: 0 auto; padding: 0 1em; line-height: 1.45; color: #222; orphans: 3; widows: 3; }
h1, h2, h3 { color: #11324d; break-after: avoid; page-break-after: avoid; }
h2 { border-bottom: 1px solid #ccc; padding-bottom: 4px; margin-top: 2em; }
h3 { font-size: 1.1em; margin-top: 1.2em; }
p, li, blockquote, pre, table { break-inside: avoid; page-break-inside: avoid; }
tr { break-inside: avoid; page-break-inside: avoid; }
table { border-collapse: collapse; width: 100%; margin: 1em 0; }
th, td { border: 1px solid #bbb; padding: 6px 10px; text-align: left; }
th { background: #f0f0f0; }
code, pre { background: #f5f5f5; border-radius: 3px; }
pre { padding: 10px; overflow-x: auto; }
img { max-width: 100%; break-inside: avoid; page-break-inside: avoid; }
p:has(> img) { break-after: avoid; page-break-after: avoid; }
p:has(+ table), p:has(+ pre), p:has(+ blockquote),
p:has(+ p + table), p:has(+ p + pre), p:has(+ p + blockquote) { break-after: avoid; page-break-after: avoid; }
blockquote { border-left: 4px solid #11324d; margin: 1em 0; padding: 0.2em 1em; background: #f7f9fb; }
a { color: #0a5ba8; text-decoration: none; }
.toc { column-count: 2; column-gap: 2em; break-inside: avoid; page-break-inside: avoid; }
.toc-section { font-weight: bold; color: #11324d; font-size: 1.15em; margin: 1.4em 0 0.6em 0; column-span: all; }
.toc-row { display: flex; align-items: baseline; margin: 0.35em 0; break-inside: avoid; page-break-inside: avoid; }
.toc-chapter { margin: 0.7em 0 0.2em 0; }
.toc-chapter a { font-weight: 700; font-size: 1em; color: #11324d; }
.toc-subsection { margin: 0.25em 0 0 2.5em; }
.toc-subsection a { font-weight: 600; font-size: 0.95em; color: #1a4d7a; }
.toc-subsubsection { margin: 0em 0 0 5em; }
.toc-subsubsection a { font-weight: 500; font-size: 0.88em; color: #2d5a8c; }
.toc-row a { text-decoration: none; }
.toc-row a:hover { text-decoration: underline; }
.toc-fill { flex: 1; border-bottom: 1px dotted #bbb; margin: 0 0.4em; height: 0.5em; }
.toc-page { min-width: 2.5em; text-align: right; color: #666; font-size: 0.9em; font-weight: 500; }
.toc-desc { color: #888; font-size: 0.82em; margin: -0.15em 0 0.3em 2.5em; font-style: italic; }
"@
[System.IO.File]::WriteAllText($cssFile, $css, $utf8NoBom)

function Build-Pdf([string]$markdownText, [string]$outputPdfPath) {
    [System.IO.File]::WriteAllText($mdSlice, $markdownText, $utf8NoBom)
    & pandoc $mdSlice -f gfm -t html5 --standalone --metadata pagetitle="QMX+ Panadapter User Guide $fwVersion" --css "$([System.IO.Path]::GetFileName($cssFile))" -o $htmlOut
    if ($LASTEXITCODE -ne 0) { Write-Error "pandoc conversion failed" }

    $htmlContent = Get-Content -Raw -Encoding UTF8 $htmlOut

    # Fix chapter header IDs
    foreach ($e in $chapters + $appendices) {
        $escText = [regex]::Escape($e.Numbered)
        $pattern = "<h2 id=`"[^`"]*`">\s*$escText\s*</h2>"
        $replacement = "<h2 id=`"$($e.Id)`">$($e.Numbered)</h2>"
        $htmlContent = $htmlContent -replace $pattern, $replacement
    }

    # Fix subsection and nested subsection header IDs
    foreach ($c in $chapters) {
        if ($allSubsections.ContainsKey($c.Id)) {
            foreach ($sub in $allSubsections[$c.Id]) {
                $escText = [regex]::Escape("$($c.Num).$($sub.Num). $($sub.Title)")
                $subId = "$($c.Id)-$($sub.Id)"
                $pattern = "<h3 id=`"[^`"]*`">\s*$escText\s*</h3>"
                $replacement = "<h3 id=`"$subId`">$($c.Num).$($sub.Num). $($sub.Title)</h3>"
                $htmlContent = $htmlContent -replace $pattern, $replacement

                # Fix nested #### headers
                if ($sub.ContainsKey('Nested') -and $sub.Nested.Count -gt 0) {
                    foreach ($nested in $sub.Nested) {
                        $escNestedText = [regex]::Escape("$($c.Num).$($sub.Num).$($nested.Num). $($nested.Title)")
                        $nestedId = "$subId-$($nested.Id)"
                        $nestedPattern = "<h4 id=`"[^`"]*`">\s*$escNestedText\s*</h4>"
                        $nestedReplacement = "<h4 id=`"$nestedId`">$($c.Num).$($sub.Num).$($nested.Num). $($nested.Title)</h4>"
                        $htmlContent = $htmlContent -replace $nestedPattern, $nestedReplacement
                    }
                }
            }
        }
    }

    [System.IO.File]::WriteAllText($htmlOut, $htmlContent, $utf8NoBom)

    $htmlUri = "file:///" + ($htmlOut -replace '\\', '/')
    Remove-Item $outputPdfPath -ErrorAction SilentlyContinue
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    & $edgePath --headless --disable-gpu --no-sandbox --print-to-pdf="$outputPdfPath" --no-pdf-header-footer $htmlUri 2>$null
    $ErrorActionPreference = $prevEap

    # Wait for the file to APPEAR and then to STOP GROWING.
    #
    # This was a flat 15 s, which quietly became too short as the guide grew:
    # at 93 pages a cold headless render overran it, the script errored, and a
    # second run "fixed" it only because the browser was warm. A build step that
    # fails roughly every other time is one people learn to re-run instead of
    # believe, so give it real headroom - it costs nothing when the render is
    # quick. Waiting for a stable size also stops the page-number pass from
    # reading a half-written PDF.
    $deadline = (Get-Date).AddSeconds(120)
    while (-not (Test-Path $outputPdfPath) -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
    if (-not (Test-Path $outputPdfPath)) {
        Write-Error "PDF was not produced at $outputPdfPath within 120 s (headless render timed out)"
        return
    }
    $lastLen = -1
    while ((Get-Date) -lt $deadline) {
        $len = (Get-Item $outputPdfPath).Length
        if ($len -gt 0 -and $len -eq $lastLen) { break }
        $lastLen = $len
        Start-Sleep -Milliseconds 400
    }
}

function Get-HeadingPages([string]$pdfPath, $entries) {
    $raw = & pdftotext -layout $pdfPath - 2>$null
    $joined = [string]::Join("`n", $raw)
    $pages = $joined -split "`f"
    $contentsPage = 0
    for ($i = 0; $i -lt $pages.Count; $i++) {
        if ($pages[$i] -match '(?m)^\s*Contents\s*$') { $contentsPage = $i; break }
    }
    $cursor = $contentsPage + 1
    $map = @{}
    foreach ($e in $entries) {
        $needle = [regex]::Escape($e.Numbered)
        $found = -1
        for ($i = $cursor; $i -lt $pages.Count; $i++) {
            if ($pages[$i] -match $needle) { $found = $i; break }
        }
        if ($found -lt 0) { $found = $cursor }
        $map[$e.Id] = $found + 1
        $cursor = $found
    }
    return $map
}

$allEntries = $chapters + $appendices

# Also collect subsection and nested subsection page numbers
$allEntriesForPages = New-Object System.Collections.Generic.List[object]
foreach ($e in $allEntries) {
    $allEntriesForPages.Add($e)
}
foreach ($c in $chapters) {
    if ($allSubsections.ContainsKey($c.Id)) {
        foreach ($sub in $allSubsections[$c.Id]) {
            $subId = "$($c.Id)-$($sub.Id)"
            $allEntriesForPages.Add(@{ Id = $subId; Numbered = "$($c.Num).$($sub.Num). $($sub.Title)" })

            # Also add nested subsections
            if ($sub.ContainsKey('Nested') -and $sub.Nested.Count -gt 0) {
                foreach ($nested in $sub.Nested) {
                    $nestedId = "$subId-$($nested.Id)"
                    $allEntriesForPages.Add(@{ Id = $nestedId; Numbered = "$($c.Num).$($sub.Num).$($nested.Num). $($nested.Title)" })
                }
            }
        }
    }
}

# Pass 1: render with placeholders
Build-Pdf $fullDocTemplate $passPdf
$pageMap = Get-HeadingPages $passPdf $allEntriesForPages.ToArray()

# Pass 2: substitute real page numbers
function Apply-PageNumbers([string]$docText, $map) {
    $out = $docText
    foreach ($key in $map.Keys) {
        $out = $out.Replace("{{PAGE:$key}}", [string]$map[$key])
    }
    return $out
}
$finalDoc = Apply-PageNumbers $fullDocTemplate $pageMap
Build-Pdf $finalDoc $pdfOut

# Sanity check
$verifyMap = Get-HeadingPages $pdfOut $allEntriesForPages.ToArray()
$mismatch = $false
foreach ($key in $pageMap.Keys) {
    if ($verifyMap[$key] -ne $pageMap[$key]) { $mismatch = $true; break }
}
if ($mismatch) {
    Write-Host "Page numbers shifted; re-rendering with corrected numbers..."
    $finalDoc = Apply-PageNumbers $fullDocTemplate $verifyMap
    Build-Pdf $finalDoc $pdfOut
}

Remove-Item $mdSlice, $htmlOut, $cssFile, $passPdf -ErrorAction SilentlyContinue

# --- keep README link current ----
$newReadmeText = [regex]::Replace(
    (Get-Content -Raw -Encoding UTF8 $readme),
    'docs/QMX-Panadapter-UserGuide(-v[\d.]+)?\.pdf',
    "docs/$pdfName"
)
[System.IO.File]::WriteAllText($readme, $newReadmeText, $utf8NoBom)

# --- keep the published site's copy and its links current ----
# Why this exists: this script used to rewrite README.md ONLY, and deleted every
# old versioned PDF from docs/. The site's own copy under docs/mkdocs/ and the
# links pointing at it were left to be updated by hand at release time. The copy
# got done; the links did not. Found 2026-10-05: docs/mkdocs/releases.md still
# linked QMX-Panadapter-UserGuide-v1.16.9.pdf, four releases after that file was
# deleted - a 404 on the published "User Guide PDF" button. Every release that
# leaves a versioned link behind creates another one, so fix the generator, not
# the link.
$mkdocsDir = Join-Path $docsDir "mkdocs"
if (Test-Path $mkdocsDir) {
    Get-ChildItem -Path $mkdocsDir -Filter "QMX-Panadapter-UserGuide-v*.pdf" -ErrorAction SilentlyContinue |
        Remove-Item -ErrorAction SilentlyContinue
    Copy-Item $pdfOut (Join-Path $mkdocsDir $pdfName) -Force

    # Links inside docs/mkdocs/ are relative to that folder, so they carry no
    # "docs/" prefix - a different pattern from the README rewrite above.
    Get-ChildItem -Path $mkdocsDir -Filter *.md -Recurse -ErrorAction SilentlyContinue | ForEach-Object {
        $orig = Get-Content -Raw -Encoding UTF8 $_.FullName
        $updated = [regex]::Replace($orig, 'QMX-Panadapter-UserGuide-v[\d.]+\.pdf', $pdfName)
        if ($updated -ne $orig) {
            [System.IO.File]::WriteAllText($_.FullName, $updated, $utf8NoBom)
            Write-Host "  relinked PDF in $($_.FullName.Substring($repoRoot.Length + 1))"
        }
    }
}

Write-Host "✅ Wrote $pdfOut with nested chapter.subsection numbering and clickable TOC"

# fetch-models.ps1: puts the five MediaPipe models (Apache-2.0, Qualcomm AI Hub release v0.68.0) that Kiyo Studio
# uses for the face mesh, hands and person mask into models\ beside kiyo-studio.exe. The models are not in this
# repo. Every stage is checked against the admitted SHA-256 (the zip, each unpacked file, each converted file)
# and the script stops on the first mismatch. Needs tools\onnxfix.exe (build.cmd builds it).
#   powershell -ExecutionPolicy Bypass -File tools\fetch-models.ps1 [-Out C:\kiyo-studio\models] [-Zips C:\folder]
# -Zips: a folder that already holds the three zips (mediapipe_face.zip, ...); nothing is downloaded then.
param([string]$Out = (Join-Path (Split-Path $PSScriptRoot) 'models'), [string]$Zips = '')
$ErrorActionPreference = 'Stop'
$base = 'https://qaihub-public-assets.s3.us-west-2.amazonaws.com/qai-hub-models/models'
$packs = @(
  @{ n = 'mediapipe_face'; sha = '06ffe2fa298f66dda229e814614ea13225d68a7d716032e892791c5ef5210308'; files = @('face_detector', 'face_landmark_detector') },
  @{ n = 'mediapipe_hand'; sha = '0b58328e8c0c02495e6830ff2f52059bfe07c51cc643395517c79548e08b4f66'; files = @('hand_detector', 'hand_landmark_detector') },
  @{ n = 'mediapipe_selfie'; sha = 'e37ba47ad6b44f7aaa98c408303aedb3833ad635c6f779a1720aff1c1ba576fa'; files = @('mediapipe_selfie') }
)
$unpacked = @{
  'face_detector.onnx' = 'd78285830ce163dda791e97239e3c25d40b770d895a896c01a7aa4d6b45d658b'
  'face_detector.data' = 'b3be3dc416cc2935ecb89564601bdb47903bdc88b67ed2b1652ac606956442e3'
  'face_landmark_detector.onnx' = '5eeac9a0871ccfbcf7fe1102e992800a45a0cc685d516c47d7f38e95284433d3'
  'face_landmark_detector.data' = '7b4be428f66b16768aecb31954848ec9512eb444f13eaf6fc4690acc981d9732'
  'hand_detector.onnx' = '72e3133b7959527f1bfeeb5b6d81c07ddbe79095b238e1ea1255a99cabd4a026'
  'hand_detector.data' = '116f4623d963576ce8ebbd27c0293200c4a09fd4bfc083ec97bf34f8f01e0807'
  'hand_landmark_detector.onnx' = '902a16b5712976de5a0ac5b01460f05bf00e821e0224057576686e99adfaea70'
  'hand_landmark_detector.data' = '5fed69d3a023cf60f8a385c6f884a92b0b96fd939c41bb5182dcd9657f76094f'
  'mediapipe_selfie.onnx' = 'd40ca6a790e2b08b47a3507b1d7564176647a320711e00ea358157dbca2e4fd0'
  'mediapipe_selfie.data' = '91aef851b713db7a7e680ff5a63866e14be07f9dc2c9161812becbe6ba2beb9f'
}
# The same hashes kiyo-mp.cpp checks before it loads a model.
$converted = @{
  'face_detector.onnx' = 'c3cf232b4cdeaf97a3e6fa527cd0272420b80e81b54ca031e3e474d56e733862'
  'face_landmark_detector.onnx' = 'cc1758f806f67890395af3f63c19a4898880f02ea92d8e82fc94aa2208bd6821'
  'hand_detector.onnx' = '9cd36c33b0d750957f7884ac08a0c8c57c8fe6229d224c68e2ac22061f8817c7'
  'hand_landmark_detector.onnx' = '1709720323fd0902cfd36264fc229ab7097e1e1454d600bcf25ed56f9f74727d'
  'mediapipe_selfie.onnx' = 'fe2235fed513c7deee8eb194cb0c892730b8a6e5d0dc4cb0aef2a3eeb758a114'
}
function Check($path, $want) {
  $got = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLower()
  if ($got -ne $want) { throw "$path`: SHA-256 $got, expected $want. Stopped; nothing was installed from it." }
}
$fix = Join-Path $PSScriptRoot 'onnxfix.exe'
if (-not (Test-Path $fix)) { throw "tools\onnxfix.exe is missing: run build.cmd first." }
$work = Join-Path ([IO.Path]::GetTempPath()) ('kiyo-models-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $work, $Out | Out-Null
try {
  foreach ($p in $packs) {
    $zip = Join-Path $work "$($p.n).zip"
    if ($Zips) { Copy-Item -LiteralPath (Join-Path $Zips "$($p.n).zip") $zip }
    else {
      $url = "$base/$($p.n)/releases/v0.68.0/$($p.n)-onnx-float.zip"
      Write-Host "download $url"
      Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip
    }
    Check $zip $p.sha
    $dir = Join-Path $work $p.n
    Expand-Archive -LiteralPath $zip -DestinationPath $dir
    foreach ($f in $p.files) {
      $src = Join-Path $dir "$($p.n)-onnx-float\$($f)_onnx"
      Check (Join-Path $src "$f.onnx") $unpacked["$f.onnx"]
      Check (Join-Path $src "$f.data") $unpacked["$f.data"]
      $tmp = Join-Path $work "$f.onnx"
      & $fix (Join-Path $src "$f.onnx") $tmp 19
      if ($LASTEXITCODE -ne 0) { throw "onnxfix failed on $f.onnx" }
      Check $tmp $converted["$f.onnx"]
      Copy-Item -LiteralPath $tmp (Join-Path $Out "$f.onnx") -Force
      Write-Host "ok $f.onnx"
    }
  }
  Write-Host "models ready in $Out"
} finally { Remove-Item -Recurse -Force -LiteralPath $work -ErrorAction SilentlyContinue }

#requires -Version 7.0
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$Path,
    [Parameter(Mandatory)][ValidatePattern('^[0-9A-Fa-f]{40}$')][string]$Thumbprint
)
$ErrorActionPreference = 'Stop'
$file = Get-Item -LiteralPath $Path
$bytes = [IO.File]::ReadAllBytes($file.FullName)
$body = [Text.Encoding]::UTF8.GetString($bytes) | ConvertFrom-Json
if ($body.format -ne 'esp-rc-decision/1' -or $body.simulation -ne $false -or
    $body.reference.simulation -ne $false -or $body.state -notin 'APPROVED','SUSPENDED','REVOKED') {
    throw 'Expected a hardware reference decision'
}
$cert = Get-Item -LiteralPath "Cert:\CurrentUser\My\$Thumbprint"
$key = [Security.Cryptography.X509Certificates.ECDsaCertificateExtensions]::GetECDsaPrivateKey($cert)
if (!$key) { throw 'ECDSA key required' }
try {
    $pub = $key.ExportParameters($false)
    if ($pub.Curve.Oid.Value -ne '1.2.840.10045.3.1.7') { throw 'P-256 required' }
    $xy = [BitConverter]::ToString([byte[]]($pub.Q.X + $pub.Q.Y)).Replace('-','')
    Write-Output "ReferencePublicKey = $xy"
    $hash = (Get-FileHash -InputStream ([IO.MemoryStream]::new($bytes)) -Algorithm SHA256).Hash
    $target = "$($body.reference.id) v$($body.reference.revision) $($body.state) until $($body.until) SHA256 $hash"
    if ($PSCmdlet.ShouldProcess($target,'Sign reviewed decision')) {
        $sig = $key.SignData($bytes,[Security.Cryptography.HashAlgorithmName]::SHA256,
            [Security.Cryptography.DSASignatureFormat]::IeeeP1363FixedFieldConcatenation)
        $out = [IO.File]::Open($file.FullName+'.sig',[IO.FileMode]::CreateNew)
        try { $out.Write($sig,0,$sig.Length) } finally { $out.Dispose() }
    }
} finally { $key.Dispose() }

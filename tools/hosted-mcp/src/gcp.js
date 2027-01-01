// A token for the service account the container runs as (Cloud Run metadata server).
let cached = null;

async function accessToken() {
  if (cached && cached.until > Date.now()) return cached.token;
  const res = await fetch("http://metadata.google.internal/computeMetadata/v1/instance/service-accounts/default/token", {
    headers: { "Metadata-Flavor": "Google" },
    signal: AbortSignal.timeout(5000),
  });
  if (!res.ok) throw new Error(`metadata server: ${res.status}`);
  const j = await res.json();
  cached = { token: j.access_token, until: Date.now() + (j.expires_in - 60) * 1000 };
  return cached.token;
}

module.exports = { accessToken };

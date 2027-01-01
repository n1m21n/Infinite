#!/bin/sh
# Every end-to-end check against the built image, on this machine. Usage: test/e2e.sh [image]
set -eu
cd "$(dirname "$0")/.."
IMAGE=${1:-infinite-hosted-mcp}
export E2E_KEY=testkey-abcdefghijklmnop-123456
SECRET=$(head -c 32 /dev/urandom | od -An -tx1 | tr -d ' \n')
URL=http://localhost:8080
trap 'docker rm -f inf-e2e >/dev/null 2>&1; docker volume rm inf-e2e-data >/dev/null 2>&1 || true' EXIT

up() {
  docker rm -f inf-e2e >/dev/null 2>&1 || true
  docker run -d --name inf-e2e --network host --cpus=2 --memory=4g -e SERVER_SECRET="$SECRET" -e BASE_URL=$URL "$@" "$IMAGE" >/dev/null
  for i in $(seq 50); do curl -sf --noproxy '*' $URL/health >/dev/null && return; sleep 0.2; done
  docker logs inf-e2e; return 1
}

echo "== tools and hostile patches"
up -e AUTH_MODE=keys -e API_KEYS=$E2E_KEY -e DAILY_RENDERS=100 -e JOB_TIMEOUT=45
node test/e2e.js $URL

echo "== the sandbox on its own"
docker run --rm --network none --cpus=2 --memory=4g -v "$PWD/test:/opt/mcp/hosted-mcp/test:ro" --entrypoint /usr/local/bin/node "$IMAGE" /opt/mcp/hosted-mcp/test/sandbox.js

echo "== sign-in"
up -e AUTH_MODE=google -e OIDC_ISSUER=http://127.0.0.1:9911 -e OIDC_CLIENT_ID=test-client -e OIDC_CLIENT_SECRET=test-secret
node test/oauth.js $URL

echo "== daily limit, kept across a new container"
set -- -e AUTH_MODE=keys -e API_KEYS=$E2E_KEY -e DAILY_RENDERS=2 -v inf-e2e-data:/var/lib/infinite-mcp
up "$@"; node test/quota.js $URL 3
up "$@"; node test/quota.js $URL 1 | grep "refused: You have used today"

echo "== monthly stop"
up -e AUTH_MODE=keys -e API_KEYS=$E2E_KEY -e MONTHLY_RENDERS=2
said=$(node test/quota.js $URL 3); echo "$said"
echo "$said" | grep -q "refused: The free limit for this month"

echo "== the meter on every request, and repeat downloads"
up -e AUTH_MODE=keys -e API_KEYS=$E2E_KEY -e MONTHLY_OUT_MB=2
node test/meter.js $URL
echo "== all end-to-end checks passed"

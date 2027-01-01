# Deploying the hosted Infinite MCP (draft, nothing here has been run on Google Cloud)

Needs the owner: a Google Cloud account with billing, and the choices marked [ ]. Use one Tier 1 US
region for everything (us-central1 below): the free amounts are counted there.

## 1. Money: what stops, and what can still be charged

**The server stops itself.** It counts every request, its seconds, every byte it sends (each repeat
download too), renders and their storage, and refuses before a limit is passed. If it cannot read or
write its counts, it refuses. Months and days are US Pacific, like Google's.

**That is not a guarantee of a zero bill.** No setting on Google's side is one either, once a paid
billing account is attached. Still possible:

- **Requests that arrive after the stop.** Google bills the compute and the request even when the server
  only says no. Normal use stays small; someone flooding the address all day could cost about $5 a day.
  The spend cap below is what stops that.
- **Downloads from outside North America.** Google words the free 1 GB as "from North America" on one
  page and "within North America" on another. If the second applies, other people's downloads cost about
  $0.12 per GB, and the server's own stop keeps that near $0.10 a month (about $0.20 for China or Australia).
- **Other use of the same billing account**, which shares the free allowances. Use an account with
  nothing else on it.
- A second image kept in Artifact Registry, or very many cold starts reading secrets: cents.

**Set a spend cap** (Billing → Budgets & alerts → Create → *Spend cap enforcement*, this project,
service Cloud Run): **$4**. It counts list price before the free tier is taken off, and the free 90,000
instance-seconds are about $5.20 at list price, so $4 pauses the service while it is still free.
Per Google's documentation it is not instant (overage is billed), covers only the one service (not
storage, database or registry), and does not stop work already running.

Google's other option, a script that removes billing from the project when a budget is passed, is also
delayed and may delete data. The only state in which Google says "you aren't billed" is a Free Trial
account that has not been upgraded, which ends after 90 days.

Sources: docs.cloud.google.com/billing/docs/how-to/budgets-spend-caps,
docs.cloud.google.com/free/docs/free-cloud-features,
docs.cloud.google.com/billing/docs/how-to/disable-billing-with-notifications (read 2027-01-01).

## 2. Create the pieces

    gcloud services enable run.googleapis.com firestore.googleapis.com storage.googleapis.com \
      artifactregistry.googleapis.com secretmanager.googleapis.com
    gcloud artifacts repositories create infinite --repository-format=docker --location=us-central1
    gcloud firestore databases create --location=us-central1
    gcloud firestore fields ttls update expireAt --collection-group=infinite_mcp --enable-ttl
    gcloud storage buckets create gs://[BUCKET] --location=us-central1 --uniform-bucket-level-access \
      --public-access-prevention --soft-delete-duration=0
    echo '{"rule":[{"action":{"type":"Delete"},"condition":{"age":1}}]}' > life.json
    gcloud storage buckets update gs://[BUCKET] --lifecycle-file=life.json
    gcloud iam service-accounts create infinite-mcp

Give `infinite-mcp` only: `roles/datastore.user`, `roles/storage.objectUser` on the bucket, and
`roles/secretmanager.secretAccessor` on the two secrets. Nothing else: this is the account a sandbox
escape would get.

Secrets: `SERVER_SECRET` (`openssl rand -hex 32`) and `OIDC_CLIENT_SECRET`.

## 3. Sign-in

In Google Cloud "Google Auth Platform": an External app, scope `openid` only, published, with the privacy
page URL. Create a Web client with redirect URI `https://[HOST]/oauth/callback`. A domain of your own is
safer than the `run.app` address for Google's checks.

## 4. Build and deploy

    docker build -f tools/hosted-mcp/Dockerfile -t us-central1-docker.pkg.dev/[PROJECT]/infinite/mcp .
    docker push us-central1-docker.pkg.dev/[PROJECT]/infinite/mcp
    gcloud run deploy infinite-mcp --image us-central1-docker.pkg.dev/[PROJECT]/infinite/mcp \
      --region us-central1 --service-account infinite-mcp@[PROJECT].iam.gserviceaccount.com \
      --execution-environment gen2 --cpu 2 --memory 4Gi --concurrency 8 --min-instances 0 --max-instances 1 \
      --cpu-boost --timeout 240 --allow-unauthenticated \
      --set-env-vars AUTH_MODE=google,STORE=firestore,ARTIFACTS=gcs,FIRESTORE_PROJECT=[PROJECT],GCS_BUCKET=[BUCKET],BASE_URL=https://[HOST],OIDC_CLIENT_ID=[ID],RENDER_QUEUE=3 \
      --set-secrets SERVER_SECRET=server-secret:latest,OIDC_CLIENT_SECRET=oidc-secret:latest

`--allow-unauthenticated` is needed so Claude can reach the sign-in pages; the server does its own
authentication. Keep one image version in Artifact Registry (a cleanup policy): 0.5 GB is free and one
version is about 0.26 GB.

## 5. Check before telling anyone

1. The log's start line must say `sandbox seccomp=true`. If it says `landlock=0`, the other layers still
   apply; decide whether that is acceptable (`REQUIRE_LANDLOCK=1` refuses to start without it). The
   server does not start at all if it cannot isolate jobs.
2. In Claude: Settings → Connectors → Add custom connector → `https://[HOST]/mcp`. Sign in, render one
   sound and one picture, open both links, reopen the `.inf` in the app.
3. Read the billed instance seconds after a day and compare with the numbers measured locally.

## Private test without Google sign-in

`AUTH_MODE=keys`, `API_KEYS=<long random key>`: works with Claude Code
(`claude mcp add --transport http infinite https://[HOST]/mcp --header "Authorization: Bearer <key>"`).

## Testing locally

    docker build -f tools/hosted-mcp/Dockerfile -t infinite-hosted-mcp .
    cd tools/hosted-mcp && npm ci && npm test && test/e2e.sh
    # speed: start a server in keys mode, then E2E_KEY=<key> node test/bench.js http://localhost:8080

## Settings

All are environment variables; defaults are in `src/config.js`. The ones worth knowing:
`DAILY_RENDERS` (20 per person), `MONTHLY_SECONDS` (70000), `MONTHLY_RENDERS` (4500, under Cloud
Storage's 5,000 free writes), `MONTHLY_OUT_MB` (850, under the free 1 GB, downloads and replies
together), `MONTHLY_REQUESTS` (30000), `DAILY_REQUESTS` (2000, keeps Firestore under its free daily
writes), `JOB_TIMEOUT` (60 s). Keep `--max-instances 1`: it bounds what a flood can cost.

The image includes the LAME MP3 encoder (LGPL), Ubuntu's package, unmodified.

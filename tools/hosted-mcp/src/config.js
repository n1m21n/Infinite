// Every knob comes from the environment. Defaults are sized for 2 vCPU / 4 GiB on Cloud Run.
const num = (name, def) => {
  const v = process.env[name];
  if (v === undefined || v === "") return def;
  const n = Number(v);
  if (!Number.isFinite(n) || n < 0) throw new Error(`${name} must be a number >= 0`);
  return n;
};

function load() {
  const port = num("PORT", 8080);
  return {
    port,
    baseUrl: (process.env.BASE_URL || `http://localhost:${port}`).replace(/\/+$/, ""),
    allowedOrigins: (process.env.ALLOWED_ORIGINS || "https://claude.ai,https://claude.com").split(",").filter(Boolean),

    authMode: process.env.AUTH_MODE || "",                 // google | keys | none
    allowAnonymous: process.env.ALLOW_ANONYMOUS === "1",
    secret: process.env.SERVER_SECRET || "",               // signs tokens and file links; hashes identities
    apiKeys: (process.env.API_KEYS || "").split(",").map((s) => s.trim()).filter(Boolean),
    oidc: {
      issuer: (process.env.OIDC_ISSUER || "https://accounts.google.com").replace(/\/+$/, ""),
      clientId: process.env.OIDC_CLIENT_ID || "",
      clientSecret: process.env.OIDC_CLIENT_SECRET || "",
    },

    store: process.env.STORE || "file",                    // file | firestore | memory
    storeDir: process.env.STORE_DIR || "/var/lib/infinite-mcp",
    firestoreProject: process.env.FIRESTORE_PROJECT || "",
    artifacts: process.env.ARTIFACTS || "local",           // local | gcs
    artifactsDir: process.env.ARTIFACTS_DIR || "/var/lib/infinite-mcp/files",
    gcsBucket: process.env.GCS_BUCKET || "",
    linkSeconds: num("LINK_SECONDS", 24 * 3600),

    engine: {
      binary: process.env.INFINITE_BIN || "/opt/infinite/Infinite",
      encoder: process.env.ENCODER_BIN || "/usr/bin/lame",
      jail: process.env.JAIL_BIN || "/opt/infinite/jail",
      jobsDir: process.env.JOBS_DIR || "/var/jobs",
      shaderCache: process.env.SHADER_CACHE_DIR || "/opt/infinite/shader-cache",
      needLandlock: process.env.REQUIRE_LANDLOCK === "1",
      slots: num("RENDER_SLOTS", 1),                       // jobs at once in this instance
      queue: num("RENDER_QUEUE", 8),
      timeoutSec: num("JOB_TIMEOUT", 60),
      cpuSec: num("JOB_CPU_SECONDS", 110),
      memBytes: num("JOB_MEMORY_MB", 2048) * 1048576,
      fileBytes: num("JOB_FILE_MB", 32) * 1048576,
      dirBytes: num("JOB_DIR_MB", 64) * 1048576,
      threads: num("JOB_THREADS", 128),
    },

    max: {
      requestBytes: num("MAX_REQUEST_KB", 256) * 1024,
      patchBytes: num("MAX_PATCH_KB", 100) * 1024,
      nodes: num("MAX_NODES", 64),
      codeBytes: num("MAX_CODE_KB", 16) * 1024,
      soundSeconds: num("MAX_SOUND_SECONDS", 30),
      pictureSide: num("MAX_PICTURE_SIDE", 1280),
      pictureTime: num("MAX_PICTURE_TIME", 10),
    },

    quota: {
      rendersPerDay: num("DAILY_RENDERS", 20),             // per person
      checksPerDay: num("DAILY_CHECKS", 100),              // per person, validate only
      // Every figure below sits under a Google free allowance, and reaching one refuses the caller.
      // Instance-seconds a month: Cloud Run's free 90,000 at 2 vCPU / 4 GiB.
      monthSeconds: num("MONTHLY_SECONDS", 70000),
      monthRenders: num("MONTHLY_RENDERS", 4500),          // Cloud Storage: 5,000 free writes
      // Everything sent, replies and downloads: 1 GB of free outbound data, less a margin.
      monthBytes: num("MONTHLY_OUT_MB", 850) * 1000000,
      monthRequests: num("MONTHLY_REQUESTS", 30000),       // Cloud Storage: 50,000 free reads
      dayRequests: num("DAILY_REQUESTS", 2000),            // Firestore: 20,000 free writes a day
      requestSeconds: num("REQUEST_SECONDS", 1),           // taken for each request, more if it runs longer
      startupSeconds: num("STARTUP_SECONDS", 15),          // taken once by each new instance
      replyBytes: num("REPLY_RESERVE_KB", 256) * 1024,     // held for each reply until its size is known
      overheadSeconds: num("CALL_OVERHEAD_SECONDS", 2),
    },
  };
}

function check(cfg) {
  if (!["google", "keys", "none"].includes(cfg.authMode)) throw new Error("set AUTH_MODE to google, keys or none");
  if (cfg.authMode === "none" && !cfg.allowAnonymous) throw new Error("AUTH_MODE=none also needs ALLOW_ANONYMOUS=1 (testing only)");
  if (cfg.secret.length < 32) throw new Error("SERVER_SECRET must be at least 32 characters");
  if (cfg.authMode === "keys" && !cfg.apiKeys.length) throw new Error("AUTH_MODE=keys needs API_KEYS");
  if (cfg.authMode === "google" && (!cfg.oidc.clientId || !cfg.oidc.clientSecret)) throw new Error("AUTH_MODE=google needs OIDC_CLIENT_ID and OIDC_CLIENT_SECRET");
  if (cfg.store === "firestore" && !cfg.firestoreProject) throw new Error("STORE=firestore needs FIRESTORE_PROJECT");
  if (cfg.artifacts === "gcs" && !cfg.gcsBucket) throw new Error("ARTIFACTS=gcs needs GCS_BUCKET");
}

module.exports = { load, check };

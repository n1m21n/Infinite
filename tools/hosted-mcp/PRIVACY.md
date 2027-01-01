# Privacy note (draft, not published)

This covers the hosted Infinite server, which renders sounds and pictures for Claude and other
MCP clients. It does not cover the Infinite app on your computer.

Run by: [owner's name]. Contact: [contact address].

**What the server receives.** The patch or code you (or your assistant) send, and the render settings.

**Sign-in.** You sign in with Google so the daily limit is per person. The server asks Google only for
an account identifier, not your name, email address or contacts. It does not store the identifier: it
stores a one-way keyed hash of it, used only for the limit.

**What is kept, and for how long.**

- Your patch and the rendered file: kept so the download links work. Links stop working after 24 hours,
  and the files are deleted within about two days.
- The daily count for your hashed identifier: 3 days.
- Monthly and daily totals (requests, renders, seconds of work, bytes sent; not tied to you): about 2 months
  for the monthly ones, 3 days for the daily ones.
- Server logs: the kind of job, how long it took, how much memory it used, and error messages. Our code
  logs no patches, names or account identifiers. The hosting provider (Google Cloud) also records
  requests, including IP addresses, for about 30 days.

**Who else sees it.** Google Cloud hosts the server and stores the files, and Google handles sign-in.
Your assistant's provider (for example Anthropic) sees what you send and what comes back, under its own
privacy terms. We do not sell anything, show advertising or use your patches to train anything.

**Download links.** Anyone who has a link can open it until it expires, so share it only with people
who may see the file.

**Deletion.** Files and counts expire on their own as above. To ask for earlier removal, write to the
contact address.

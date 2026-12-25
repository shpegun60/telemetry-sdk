# Notes for coding agents

What this repository is and its rules stand in [CLAUDE.md](CLAUDE.md).

## Review by Claude (separate account)

Codex reviews first. Ask Claude when Codex says its limit is used up, when
it has said nothing 20 minutes after CI turned green, or for the last pull
request before a version tag.

    gh pr edit N --add-label claude-review

- Putting the label on starts the review, on a pull request that is ready: a
  draft starts nothing. If the label stood while it was a draft, take it off
  and put it on again once it is ready.
- `claude-review-running` takes the label's place when it has begun, within a
  few minutes. If it does not, nothing picks it up later: take the label off
  and put it on again, and if that does not help, tell the owner.
- The review is done when a comment that starts with "Claude review" names
  the commit and both labels are gone.
- It comes from the owner's GitHub account but is automatic. It is not the
  owner's approval.
- After a merge that a version tag is to follow, wait until the CI run on
  `main` itself is green, and only then tag.
- Fix or answer every finding before the merge. A review is of the one commit
  it was started on. Put the label on again only after a blocking finding or a
  large change.
- "No blocking findings": correct the small ones or write them into the plan,
  and merge once CI is green, without another review.
- It builds and runs the SDK. It has no Qt: UX and the client are read only,
  so the checks with windows stay with you.
- Begun, but no comment after two hours: do not wait on, let a fresh agent
  that did not write the code review the diff, and tell the owner.
- Not for small changes of text or moved files: CI is enough.

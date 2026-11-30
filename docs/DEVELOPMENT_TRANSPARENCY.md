<!-- SPDX-FileCopyrightText: 2026 [mibli@github] -->
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Development transparency

## Scope of AI assistance

MPLFlow has been developed collaboratively with ChatGPT (OpenAI). The assistance
is substantial, not limited to autocomplete or boilerplate: it includes design
exploration, implementation and refactoring of C++ and Lua, test generation,
CMake and CI changes, debugging, documentation and release preparation.
Generated output is proposed material, not independent evidence of correctness,
originality or license compatibility.

## Human responsibility

The project maintainer (mibli) defines requirements and architectural boundaries,
reviews changes, decides what to accept, runs or reviews automated checks,
performs real OBS host testing and controls release publication. The maintainer
reports reviewing every code change through v0.2.0. Linux and Windows host QA
and automated contracts are recorded in the release documentation. These checks
are evidence of tested behavior, not a guarantee of security, absence of bugs
or legal compliance. The maintainer remains the point of contact for project
maintenance, defects, provenance and licensing concerns; AI tools are not
project maintainers or support contacts.

## Provenance and review practices

- Treat generated suggestions as untrusted until reviewed; understand ownership,
  lifetimes, concurrency, error handling and API contracts before acceptance.
- Identify external code and assets when introduced, verify their licenses,
  retain required notices and avoid incorporation if rights are unclear.
- Record dependency versions and source locations; review build and distribution
  obligations, including code compiled from third-party headers.
- Keep changes incremental and testable; require appropriate regression tests
  and real-host validation for changes affecting OBS behavior.
- Disclose material AI assistance in public descriptions rather than presenting
  generated implementation as entirely human-written.

These are maintenance practices, not a certification of historical provenance.
No exhaustive source-similarity, copyright or security audit has been completed.
If a credible provenance or license concern arises, investigate it and correct
attribution, replace or remove affected material, or suspend distribution as
appropriate. Report concerns at https://github.com/mibli/obs-mplflow/issues
with the affected version, file and relevant upstream reference where possible.

## License and user rights

This disclosure is informational. It does not change the GPL-3.0-or-later
license, add conditions to copying, modification or redistribution, transfer
responsibility to users, or create additional warranty disclaimers. The actual
license text, including its warranty and liability provisions, is in
[LICENSE](../LICENSE). See [third-party licensing](THIRD_PARTY.md) for dependency
and source references.

MPLFlow is independent of the OBS Project. This statement does not assert
compliance with or approval under any forum submission policy.

# Instance Tools - Mortoize

Aktuální pravidla tohoto forku jsou v [README_EN.md](README_EN.md).

- Právo účtu/realmu `InstanceTools.Reset.Use` (100003) řídí nákup osobního resetu.
- Každá postava platí vlastní zlato a ztrácí pouze svůj vlastní zámek.
- Ceny jsou v konfiguraci, oddělené podle datadisku a skutečné velikosti instance.
- `ResetNPC.Limits.PerWeek = 0` znamená neomezeno; jinak má každá postava/mapa/režim vlastní týdenní limit.
- Týden je výslovně v UTC; výchozí hranice je neděle 05:00 UTC.
- Nové menu podporuje angličtinu (výchozí) a češtinu (`InstanceTools.Locale = cs`).
- Staré denní dungeonové limity ani skupinový reset se na placené osobní resety nevztahují.
- VoA teleport a volitelné oživení world bossů zachovávají vlastní pravidla a nevyžadují nové právo.

Před aktualizací použijte párované změny core, novou auth migraci a nastavení popsaná v README_EN.md.
Původní katalog a historie SQL zůstávají zachované; katalogová cena/item se již na osobní reset nepřičítá.

Původní modul: [BeardBear33/mod-instance-tools](https://github.com/BeardBear33/mod-instance-tools).
Licence: [GNU Affero General Public License v3.0](LICENSE).

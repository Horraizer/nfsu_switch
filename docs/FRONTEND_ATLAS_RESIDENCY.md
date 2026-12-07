# Frontend atlas mode reentry

FrontendArt lives for the application session. load_career_pages is called
again when Underground is entered from the main menu. It rebuilds the initial
career resource set, including the early event maps. The currently selected
late-event map and magazine photo are page-owned transient resources.

Previously that rebuild copied all resident textures before adding the early
maps. A late map could therefore survive beside the entire initial map set.
At base6b01673da158c110a2596e907cfa3c32759458b4, the RSX Hard Straight Up
finish flow reproduced the exact resident-budget error on its second career
entry. Tagged measurements identified an extra 512x512 RGBA map image. It
raised the packed height beyond the existing guard. Skipping the
magazine photo still reproduced the error. A fresh process had no old map.

The rebuild now retires the previous map/background and magazine texture
groups in its candidate copy, then loads the career baseline. Publication
remains transactional; the temporary magazine group is cleared after success.
The packing algorithm, height guard, source resolution and filtering are
unchanged. The same selected map is loaded at the existing map transition.

The regression nfsu_frontend_atlas_residency_retail uses the actual persistent
FrontendArt, startup resources, progression-valid RSX packages, Hard drag63
on reverse1201, post-race result commit, magazine grant/skip and album paths,
map/menu returns and repeated same-session entries. It checks exact equality
of reentered career atlas pixels to the fresh baseline, so increasing the
cap alone cannot satisfy it. It also saves and reloads the car and progression
and submits real owned-car/frontend commands. Optional captures use the CPU
reference renderer and do not claim native device execution.

The owner-facing progress counter counts the won intro flag as well. After
internal drag63 it displays64, while the selected next event is internal64
drift. The regression does not launch that drift or other races.

Run the test executable with the retail root and an optional nonexistent
capture directory. Retail inputs remain read-only.

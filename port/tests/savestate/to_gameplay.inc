wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 180
wait 4
press START
wait 4
press A
wait 5
press A
wait 5
press A
wait_for eatlead: loading maps.3e7adf58b645e78e\.map 60
wait_for eatlead: playing movie Intro 120
wait 2
press A
wait_for eatlead: movie Intro returned 30
# The level cutscene sets its 70; pause it for a few seconds (it must keep its 70), then Y in the
# pause menu skips it.
wait_for fov: game 70\.0 120
wait 2
press START
wait_for game_state: paused 15
wait 4
press Y
wait_for cutscenes: skipping cinematic 15
# Tutorial popup 1 (two pages), then popup 2.
wait_for game_state: paused 60
wait 5
press A
wait 5
press A
wait_for game_state: unpaused 30
wait_for game_state: paused 60
wait 1
press X
wait 5
press A
wait_for game_state: unpaused 30

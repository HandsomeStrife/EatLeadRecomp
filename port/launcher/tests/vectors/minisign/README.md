# minisign test vectors

Made with the official minisign 2.0.0 (Linux x86_64 release, its own signature checked first
against the key in minisign's README):

    minisign -G -E -W -p test.pub -s test.key        # an Ed25519 key, unencrypted, tests only
    minisign -S -s test.key -m message.txt -x message.txt.minisig -t "eatlead test vector"
    minisign -S -l -s test.key -m message.txt -x message.txt.legacy.minisig -t "eatlead legacy vector"

The secret key was not kept. Note `-E`: minisign 2.x makes post-quantum (SLH-DSA) keys by default,
which the updater does not read. Release keys must be made with `-G -E` too.

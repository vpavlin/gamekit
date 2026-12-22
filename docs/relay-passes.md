# Relay passes (second draft: nothing here is built)

Reviewed on paper on 22 December 2026 by laptop/reviewer (security) and jimmy-crib/vpavlin (who wrote the mint this builds on).

Relays are free today and protected by limits. This is how they could be paid for, without accounts and without anybody
learning who plays with whom.

## What a player sees

- Finding matches, joining and playing over a direct connection stay free. A relay does next to nothing for them.
- When a relay has to carry the game, it uses a **pass**, by itself. The first minutes of a day are free.
- "Get 100 passes" opens the LEZ wallet; one confirmation, and they're on this computer. The menu says how many are left.
- A host can choose to cover their guests, who then need nothing.

## What a pass is

A key pair the player makes, whose public key the **mint** has signed without seeing it (blind RSA, RFC 9474: any relay
can check it with the mint's public key, without asking the mint). The variant is RSABSSA-SHA384-PSS-Randomized, the RFC's
default. The mint uses one signing key per period and price, for example "first week of January 2027". What a pass is worth
and when it ends belongs to that key, not to the pass, so all of a period's passes look alike.

**Everybody must see the same key.** With a key of its own for one buyer, a mint could recognise that buyer's passes later,
and unlike the RLN mint's scheme, blind RSA can't show that this didn't happen. So the mint publishes its keys ahead, on the
LEZ chain, one for each period and price. Players look them up there and not at the mint; players and relays refuse any other.

| | Bytes |
|---|---|
| the pass's public key (Ed25519) | 32 |
| which mint key signed it | 8 |
| the mint's signature (RSA-2048) | 256 |

## Buying

As in the RLN gifter's mint (`vpavlin/rln-gifter-basecamp`, branch `blind-mint`), which already does this on the LEZ
testnet: ask for a quote, pay to its fresh LEZ address, send blinded keys, get blind signatures back. Refunds for unused
passes and passes given as links can come from there too. Only the signature scheme changes: that mint's (Cashu's BDHKE) can
be checked by the mint alone, so every relay would have to ask it every time.

## Using one

1. A relay's hello answer says its terms: the mints it takes, how long and how much one pass carries, and what's free. The
   game prefers a near relay, then a cheap one, within the player's limit.
2. A link through a relay starts free. The relay counts only once it really carries the game, not while a direct
   connection is still being tried.
3. Before the free time ends, the game sends a pass, signed with the pass's own key over: this relay's address and a
   number the relay just gave for this link. So a pass seen on the way can't be used by anybody else, and one relay can't use
   it at another.
4. The relay looks at what's cheap first (is the link really carried, is it a key it takes, is the pass new), then at the
   signatures, a few a second for each address. Then it adds the time. If nobody pays, the relay stops
   carrying that link, a minute after saying so. The rest of the match goes on, and a direct connection isn't touched.
5. The player's pass goes first. If they have none and the host covers guests, the host sends one for that link.

**When a relay dies** the game moves to another one, as now. There's no special free time for that: anybody could claim it
again and again. The new relay's own free minutes for the day cover it.

## Using a pass twice

Each relay remembers the passes it has seen until their period ends. Relays don't talk to each other, so one pass can work
once **at every relay**, and the mint pays it out only once. The more relays take a mint's passes, the more play one pass can
buy. This is the main weakness, and a choice: the alternative is a mint that has to be reachable for every match. What keeps
it small: passes are worth little (an hour, not a month), periods are short (a week at first), and the price allows for some
being used at more than one relay. If relays are cheated more than that, the way out is asking the mint after all.

A relay keeps the used passes of the running period in a small file, so a restart doesn't make them good again, with a limit
on how many it takes. The free minutes per address are forgotten on a restart; that's no great loss.

## Paying relays

After a period ends, a relay sends the mint the passes it took, each with the player's signature naming that relay, and no
times. The mint pays each pass out once, split between the relays it was used at, and remembers what it has paid. A relay
can't cash a pass that wasn't given to it.

The split has to stay: if every use were paid, a relay owner could buy one pass, use it at ten relays of their own and be
paid ten times. For the same reason, relays never get more for a pass than it was sold for.

## Who learns what

| | Knows | Doesn't know |
|---|---|---|
| Mint | who bought how many; later, which passes were used at which relay | which buyer a used pass belongs to |
| Relay | players' internet addresses (as today), and that a valid pass was shown | who bought it |

Three things weaken this, and players should know them:

- **Paying is public.** A payment on the LEZ chain shows which account bought how many passes. What stays hidden is which of
  the used passes were theirs.
- **Timing.** Buying one pass and using it a second later gives the buyer away. So passes are sold in batches.
- **Small crowds.** A period with three buyers hides nobody. That pulls against short periods, so one mint serves all games,
  and selling starts only when enough people play.

## What it doesn't do

- It doesn't prove which app is on the other end, or what's being sent. It limits how much, and makes it cost something.
- The free minutes can be stretched by somebody with many addresses. The relay's total limit holds that.
- It isn't free of trust: a mint can take the money and not sign, or refuse to pay relays. It can't trace or fake a
  relay's records. Anybody can run a mint, and each relay picks the ones it takes.

## To find out first

1. **How often is a relay needed?** `gk-relay` counts player-minutes carried and direct since 22 December 2026. The free
   time and the size of a pass follow from that.
2. **What is an hour worth?** A carried player uses about 70 MB an hour in Ohmageddon. A pass of one hour is a first guess.
3. **Selling passes for money** may have legal and tax sides. On the testnet it's play money; decide before it isn't.

## Order of work

1. Terms in the hello answer, free time, and passes signed by a local test mint. All of it in `sdk/test`'s pretend internet.
2. The mint: its general parts (keys, quotes, LEZ payments, refunds, the wallet for passes) move out of the RLN gifter into
   something both can use, and blind RSA goes in beside the old scheme. A reviewed library does the RSA (OpenSSL comes with
   the games already), not our own code. Then buying from the game's menu.
3. An outside review of both. Then a relay that takes passes, on the testnet.
4. Paying relays.

From the RLN mint's testnet runs, so they aren't learnt twice: a new deposit account has to be activated before money can
reach it (keep some ready); one transaction at a time per account, so payouts to relays go in batches; the chain can stall for
ten minutes, so the menu needs "paid, not seen yet"; and look at balances, not at transactions, to see what was paid.

Later, partially blind RSA (still a draft standard) could put the period and price into the pass itself, with one key for all.
Fewer keys to publish, and one bigger crowd.

Old games keep working with free relays. A relay that takes passes says so, and a game that can't pay looks for another.

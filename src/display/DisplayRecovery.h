#pragma once

// A retry starts a fresh window after the failed transaction has been closed.
// Only the game loop can accept deferred work (never boot or a recovery pass).
class DisplayRecovery
{
public:
    bool beginTick()
    {
        const bool repaint = phase == Phase::Requested;
        phase = repaint ? Phase::Repainting : Phase::Ready;
        return repaint;
    }

    bool redrawPending() const { return phase == Phase::Requested; }

    template<class Draw>
    bool draw(Draw drawOnce)
    {
        // Don't add a new highlight over a failed erase. The next tick repaints both.
        if (redrawPending()) return true;
        for (unsigned attempt = 0; attempt < 2; ++attempt)
        {
            bool transferFailed = false;
            if (drawOnce(transferFailed)) return true;
            if (!transferFailed) return false;
        }
        if (phase != Phase::Ready) return false;
        phase = Phase::Requested;
        return true; // Accepted for a single deferred repaint, not an asset failure.
    }

private:
    enum class Phase : unsigned char { Boot, Ready, Requested, Repainting };
    Phase phase = Phase::Boot;
};

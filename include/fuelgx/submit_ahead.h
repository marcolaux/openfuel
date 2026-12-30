#pragma once
// The queue of a finished frame goes to the GPU on a thread of its own while the game already computes its next step (`submitahead`).
//
// Between RenderAndPresent and FinishSubmit the game thread must leave the renderer, its buffers and textures alone.
// Exception (`tileahead`): WriteUnusedVertices to a range that no picture reads (tunable "arenacheck" checks that).

namespace fuelgx
{

// The next RenderAndPresent may return before the queue is through. Counts for that call only.
void AllowSubmitAhead();

// Game thread: waits until the queue is through. Cheap when it is.
void FinishSubmit();

// Whether the submit thread is at work at this moment; for checks only.
bool SubmitRunning();

// The same as FinishSubmit from a function that changes buffers or textures: a caller that should have waited itself gets into the log.
void FinishSubmitFor(const char* what);

} // namespace fuelgx

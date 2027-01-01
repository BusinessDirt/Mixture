public sealed class Player : Script
{
    public override (float X, float Y, bool Click) Update(
        float dt, float x, float y, bool trigger, float speed)
    {
        float distance = speed * Parameter("boost", 1f) * dt;
        return (x * distance, y * distance, trigger);
    }
}

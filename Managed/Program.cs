using Microsoft.CodeAnalysis;
using Microsoft.CodeAnalysis.CSharp;
using System.Globalization;
using System.Reflection;
using System.Text;

public abstract class Script
{
    public virtual void Create() { }
    public abstract (float X, float Y, bool Click) Update(float dt, float x, float y, bool trigger, float speed);
    public virtual void Destroy() { }
}

internal static class Program
{
    static MemoryStream Compile(string source)
    {
        var libraries = (string)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES")!;
        var references = libraries.Split(Path.PathSeparator).Append(typeof(Script).Assembly.Location)
            .Distinct().Select(path => MetadataReference.CreateFromFile(path));
        var compilation = CSharpCompilation.Create("PlayerAssembly",
            [CSharpSyntaxTree.ParseText(source, path: "Player.cs")], references,
            new CSharpCompilationOptions(OutputKind.DynamicallyLinkedLibrary));
        var image = new MemoryStream();
        var result = compilation.Emit(image);
        if (!result.Success)
            throw new InvalidOperationException(result.Diagnostics.First(d => d.Severity == DiagnosticSeverity.Error).ToString());
        var player = compilation.Assembly.GetTypeByMetadataName("Player");
        if (player is null || player.IsAbstract ||
            !SymbolEqualityComparer.Default.Equals(player.BaseType, compilation.GetTypeByMetadataName("Script")) ||
            !player.InstanceConstructors.Any(c => c.Parameters.Length == 0 && c.DeclaredAccessibility == Accessibility.Public))
            throw new InvalidOperationException("Define a concrete Player : Script with a public parameterless constructor.");
        return image;
    }

    static void Main()
    {
        CultureInfo.CurrentCulture = CultureInfo.InvariantCulture;
        var input = Console.In;
        var output = Console.Out;
        Console.SetOut(TextWriter.Null);
        Console.SetIn(TextReader.Null);
        try
        {
            var mode = input.ReadLine();
            using var image = Compile(Encoding.UTF8.GetString(Convert.FromHexString(input.ReadLine()!)));
            // Inspection stops before loading any assembly or running module initializers.
            if (mode == "check")
            {
                output.WriteLine("OK");
                return;
            }
            if (mode != "start") return;
            var type = Assembly.Load(image.ToArray()).GetType("Player", true)!;
            var instance = (Script)Activator.CreateInstance(type)!;
            instance.Create();
            try
            {
                output.WriteLine("OK");
                while (input.ReadLine() is string line && line != "stop")
                {
                    var fields = line.Split(' ');
                    var move = instance.Update(float.Parse(fields[0]), float.Parse(fields[1]),
                        float.Parse(fields[2]), fields[3] == "1", float.Parse(fields[4]));
                    output.WriteLine($"OK {move.X:R} {move.Y:R} {(move.Click ? 1 : 0)}");
                }
            }
            finally
            {
                instance.Destroy();
            }
            output.WriteLine("OK");
        }
        catch (Exception error)
        {
            var message = error.GetBaseException().Message.Replace('\r', ' ').Replace('\n', ' ');
            output.WriteLine("ERR " + message[..Math.Min(message.Length, 512)]);
        }
    }
}

#include "HeaderTool/HeaderParser.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <utility>

namespace
{
enum class ETokenType : uint8
{
	Identifier,
	/** Numbers, strings and characters: nothing here looks into them. */
	Literal,
	/** One character of punctuation, except that "::" is one token. */
	Symbol,
	End,
};

struct FToken
{
	ETokenType Type = ETokenType::End;
	std::string_view Text;
	int32 Line = 0;
	/** The comment directly before it, or empty. */
	std::string Comment;

	bool Is(std::string_view Expected) const { return Type != ETokenType::Literal && Text == Expected; }
};

struct FInclude
{
	std::string File;
	int32 Line = 0;
};

bool IsIdentifierStart(char Character)
{
	return std::isalpha(static_cast<unsigned char>(Character)) != 0 || Character == '_';
}

bool IsIdentifierPart(char Character)
{
	return std::isalnum(static_cast<unsigned char>(Character)) != 0 || Character == '_';
}

std::string_view Trim(std::string_view Text)
{
	const size_t First = Text.find_first_not_of(" \t\r\n");
	if (First == std::string_view::npos)
	{
		return {};
	}
	return Text.substr(First, Text.find_last_not_of(" \t\r\n") - First + 1);
}

/** The words of a comment's first paragraph on one line, without slashes and stars. */
std::string CleanComment(std::string_view Comment)
{
	std::string Result;
	while (!Comment.empty())
	{
		const size_t End = Comment.find('\n');
		std::string_view Line = Trim(Comment.substr(0, End));
		Comment = End == std::string_view::npos ? std::string_view() : Comment.substr(End + 1);
		while (!Line.empty() && (Line.front() == '/' || Line.front() == '*'))
		{
			Line.remove_prefix(1);
		}
		if (Line.ends_with("*/"))
		{
			Line.remove_suffix(2);
			while (!Line.empty() && Line.back() == '*')
			{
				Line.remove_suffix(1);
			}
		}
		Line = Trim(Line);
		if (!Line.empty())
		{
			Result += (Result.empty() ? "" : " ") + std::string(Line);
		}
		else if (!Result.empty())
		{
			break;
		}
	}
	return Result;
}

/** Splits a header into tokens. Directives are skipped, except that includes are listed. */
class FTokenizer
{
public:
	explicit FTokenizer(std::string_view InText) : Text(InText) {}

	std::vector<FToken> Run(std::vector<FInclude>& OutIncludes)
	{
		std::vector<FToken> Tokens;
		std::string Comment;
		bool bLineStart = true;
		while (Position < Text.size())
		{
			const char Character = Text[Position];
			if (Character == '\n')
			{
				// An empty line parts a comment from what follows.
				if (bLineStart)
				{
					Comment.clear();
				}
				bLineStart = true;
				Advance();
			}
			else if (std::isspace(static_cast<unsigned char>(Character)) != 0)
			{
				Advance();
			}
			else if (Text.substr(Position, 2) == "//")
			{
				Comment += std::string(ReadLineComment()) + '\n';
				// The line's end belongs to the comment.
				if (Position < Text.size())
				{
					Advance();
				}
				bLineStart = true;
			}
			else if (Text.substr(Position, 2) == "/*")
			{
				Comment = ReadBlockComment();
				bLineStart = false;
			}
			else if (Character == '#' && bLineStart)
			{
				ReadDirective(OutIncludes);
				Comment.clear();
			}
			else
			{
				bLineStart = false;
				FToken& Token = Tokens.emplace_back(ReadToken());
				Token.Comment = CleanComment(Comment);
				Comment.clear();
			}
		}
		Tokens.push_back({ETokenType::End, {}, Line, {}});
		return Tokens;
	}

private:
	void Advance(size_t Count = 1)
	{
		for (; Count > 0 && Position < Text.size(); --Count, ++Position)
		{
			Line += Text[Position] == '\n' ? 1 : 0;
		}
	}

	std::string_view ReadLineComment()
	{
		const size_t Start = Position;
		while (Position < Text.size() && Text[Position] != '\n')
		{
			Advance();
		}
		return Text.substr(Start, Position - Start);
	}

	std::string_view ReadBlockComment()
	{
		const size_t Start = Position;
		const size_t End = Text.find("*/", Position + 2);
		Advance((End == std::string_view::npos ? Text.size() : End + 2) - Position);
		return Text.substr(Start, Position - Start);
	}

	/** A directive goes on over lines that end in a backslash. */
	void ReadDirective(std::vector<FInclude>& OutIncludes)
	{
		const size_t Start = Position;
		const int32 StartLine = Line;
		while (Position < Text.size() && Text[Position] != '\n')
		{
			const size_t LineEnd = std::min(Text.find('\n', Position), Text.size());
			const std::string_view Rest = Trim(Text.substr(Position, LineEnd - Position));
			Advance(LineEnd - Position + (Rest.ends_with('\\') ? 1 : 0));
		}
		std::string_view Directive = Trim(Text.substr(Start + 1, Position - Start - 1));
		if (Directive.starts_with("include"))
		{
			const size_t Open = Directive.find_first_of("\"<");
			const size_t Close = Directive.find_last_of("\">");
			if (Open != std::string_view::npos && Close > Open)
			{
				OutIncludes.push_back({std::string(Directive.substr(Open + 1, Close - Open - 1)), StartLine});
			}
		}
	}

	FToken ReadToken()
	{
		FToken Token;
		Token.Line = Line;
		const size_t Start = Position;
		const char Character = Text[Position];
		if (IsIdentifierStart(Character))
		{
			while (Position < Text.size() && IsIdentifierPart(Text[Position]))
			{
				Advance();
			}
			Token.Type = ETokenType::Identifier;
			// R"( ... )", and the same with a prefix for its character type.
			const bool bRawString = Position < Text.size() && Text[Position] == '"' && Text[Position - 1] == 'R';
			if (bRawString)
			{
				const size_t Open = std::min(Text.find('(', Position), Text.size());
				const std::string Closing =
					")" + std::string(Text.substr(Position + 1, Open - std::min(Open, Position + 1))) + "\"";
				const size_t Close = Text.find(Closing, Open);
				Advance((Close == std::string_view::npos ? Text.size() : Close + Closing.size()) - Position);
				Token.Type = ETokenType::Literal;
			}
		}
		else if (std::isdigit(static_cast<unsigned char>(Character)) != 0)
		{
			// Digit separators and exponents included; 1'000 would otherwise start a character.
			while (Position < Text.size() &&
				   (IsIdentifierPart(Text[Position]) || Text[Position] == '.' || Text[Position] == '\''))
			{
				Advance();
			}
			Token.Type = ETokenType::Literal;
		}
		else if (Character == '"' || Character == '\'')
		{
			Advance();
			while (Position < Text.size() && Text[Position] != Character && Text[Position] != '\n')
			{
				Advance(Text[Position] == '\\' ? 2 : 1);
			}
			Advance();
			Token.Type = ETokenType::Literal;
		}
		else
		{
			Advance(Text.substr(Position, 2) == "::" ? 2 : 1);
			Token.Type = ETokenType::Symbol;
		}
		Token.Text = Text.substr(Start, Position - Start);
		return Token;
	}

	std::string_view Text;
	size_t Position = 0;
	int32 Line = 1;
};

/** Specifiers with their names only; values, as in Category="Door" and meta=(...), are left out. */
struct FSpecifier
{
	std::string Name;
	int32 Line = 0;
};

class FHeaderParser
{
public:
	FHeaderParser(std::vector<FToken> InTokens, FParsedHeader& OutHeader)
		: Tokens(std::move(InTokens)), Header(OutHeader)
	{
	}

	void Run()
	{
		// Braces that are open around the current token, and which of them are namespaces'.
		std::vector<bool> Scopes;
		bool bNamespace = false;
		while (Peek().Type != ETokenType::End)
		{
			const FToken& Token = Next();
			if (Token.Is("UCLASS"))
			{
				if (!Scopes.empty())
				{
					Fail(Token.Line,
						 Scopes.back() ? "a UCLASS cannot be in a namespace"
									   : "a UCLASS cannot be inside another class");
				}
				ParseClass(Token);
				bNamespace = false;
			}
			else if (Token.Is("UPROPERTY") || Token.Is("UFUNCTION") || Token.Is("GENERATED_BODY"))
			{
				Fail(Token.Line, std::string(Token.Text) + " is only for classes marked UCLASS()");
			}
			else if (Token.Is("namespace"))
			{
				bNamespace = true;
			}
			else if (Token.Is(";"))
			{
				bNamespace = false;
			}
			else if (Token.Is("{"))
			{
				Scopes.push_back(std::exchange(bNamespace, false));
			}
			else if (Token.Is("}") && !Scopes.empty())
			{
				Scopes.pop_back();
			}
		}
	}

private:
	const FToken& Peek(size_t Ahead = 0) const { return Tokens[std::min(Index + Ahead, Tokens.size() - 1)]; }

	const FToken& Next()
	{
		const FToken& Token = Peek();
		Index = std::min(Index + 1, Tokens.size() - 1);
		return Token;
	}

	void Fail(int32 Line, std::string Message) { Header.Errors.push_back({Line, std::move(Message)}); }

	/** Skips from an opening bracket, the next token, past the one that closes it. */
	void SkipBrackets()
	{
		int32 Depth = 0;
		while (Peek().Type != ETokenType::End)
		{
			const FToken& Token = Next();
			if (Token.Is("(") || Token.Is("{") || Token.Is("["))
			{
				++Depth;
			}
			else if (Token.Is(")") || Token.Is("}") || Token.Is("]"))
			{
				if (--Depth <= 0)
				{
					return;
				}
			}
		}
	}

	/** Reads "(A, B=x, meta=(...))". */
	std::vector<FSpecifier> ParseSpecifiers(const FToken& Mark)
	{
		std::vector<FSpecifier> Specifiers;
		if (!Peek().Is("("))
		{
			Fail(Mark.Line, std::string(Mark.Text) + " needs brackets: " + std::string(Mark.Text) + "()");
			return Specifiers;
		}
		Next();
		while (Peek().Type != ETokenType::End && !Peek().Is(")"))
		{
			const FToken& Token = Next();
			if (Token.Type == ETokenType::Identifier)
			{
				Specifiers.push_back({std::string(Token.Text), Token.Line});
			}
			// The value, up to the next comma.
			while (Peek().Type != ETokenType::End && !Peek().Is(",") && !Peek().Is(")"))
			{
				if (Peek().Is("("))
				{
					SkipBrackets();
				}
				else
				{
					Next();
				}
			}
			if (Peek().Is(","))
			{
				Next();
			}
		}
		Next();
		return Specifiers;
	}

	void ParseClass(const FToken& Mark)
	{
		FParsedClass Class;
		Class.Description = Mark.Comment;
		for (const FSpecifier& Specifier : ParseSpecifiers(Mark))
		{
			constexpr std::array Ignored = {"Blueprintable", "NotBlueprintable", "BlueprintType", "ClassGroup", "meta"};
			if (Specifier.Name == "Abstract")
			{
				Class.bAbstract = true;
			}
			else if (Specifier.Name == "Placeable" || Specifier.Name == "NotPlaceable")
			{
				bool& bSaid = Specifier.Name == "Placeable" ? Class.bPlaceable : Class.bNotPlaceable;
				bSaid = true;
				if (Class.bPlaceable && Class.bNotPlaceable)
				{
					Fail(Specifier.Line, "a class cannot be both Placeable and NotPlaceable");
				}
			}
			else if (std::find(Ignored.begin(), Ignored.end(), Specifier.Name) == Ignored.end())
			{
				Fail(Specifier.Line, "UCLASS has no specifier called " + Specifier.Name);
			}
		}
		if (!Peek().Is("class"))
		{
			Fail(Peek().Line, "UCLASS() must be directly before a class");
			return;
		}
		Class.Line = Next().Line;
		// "class EXPORT_MACRO alignas(16) ADoor final : public AActor {": the name is the last word before the colon.
		while (Peek().Type != ETokenType::End && !Peek().Is(":") && !Peek().Is("{") && !Peek().Is(";"))
		{
			if (Peek().Is("("))
			{
				SkipBrackets();
				continue;
			}
			const FToken& Token = Next();
			if (Token.Type == ETokenType::Identifier && !Token.Is("final"))
			{
				Class.CppName = Token.Text;
			}
		}
		if (Peek().Is(";"))
		{
			Fail(Class.Line, "UCLASS() marks the declaration of " + Class.CppName + ", not its definition");
			return;
		}
		if (Peek().Is(":"))
		{
			Next();
			ParseBase(Class);
		}
		if (Class.BaseName.empty())
		{
			Fail(Class.Line,
				 "the class " + Class.CppName +
					 " must derive from AActor, UActorComponent or another UCLASS, publicly");
		}
		CheckClassName(Class);
		if (Peek().Is("{"))
		{
			Next();
			ParseBody(Class);
		}
		Header.Classes.push_back(std::move(Class));
	}

	/** Reads the bases up to the opening brace. Only the first counts: the others can only be interfaces. */
	void ParseBase(FParsedClass& Class)
	{
		bool bPublic = false;
		bool bFirst = true;
		while (Peek().Type != ETokenType::End && !Peek().Is("{"))
		{
			const FToken& Token = Next();
			if (Token.Is(","))
			{
				bFirst = false;
			}
			else if (bFirst && Token.Is("public"))
			{
				bPublic = true;
			}
			else if (bFirst && bPublic)
			{
				// With its namespace, or the arguments of a template.
				Class.BaseName += Token.Text;
			}
		}
	}

	/** Names are the C++ names without their first letter, which says what the class is. */
	void CheckClassName(FParsedClass& Class)
	{
		const std::string& Name = Class.CppName;
		const bool bHasPrefix = Name.size() >= 2 && (Name[0] == 'A' || Name[0] == 'U') &&
								std::isupper(static_cast<unsigned char>(Name[1])) != 0;
		const size_t Scope = Class.BaseName.rfind("::");
		const bool bFromActor = Class.BaseName.substr(Scope == std::string::npos ? 0 : Scope + 2).starts_with('A');
		if (!bHasPrefix || (!Class.BaseName.empty() && Class.BaseName != "UObject" && (Name[0] == 'A') != bFromActor))
		{
			const std::string Bare = bHasPrefix ? Name.substr(1) : Name;
			Fail(Class.Line,
				 "the class " + Name + " must be called " + (bFromActor ? "A" : "U") + Bare +
					 ": actors start with A, other classes with U");
		}
		Class.Name = bHasPrefix ? Name.substr(1) : Name;
	}

	void ParseBody(FParsedClass& Class)
	{
		while (Peek().Type != ETokenType::End && !Peek().Is("}"))
		{
			if (Peek().Is("{") || Peek().Is("("))
			{
				SkipBrackets();
				continue;
			}
			const FToken& Token = Next();
			if (Token.Is("GENERATED_BODY"))
			{
				if (Class.BodyLine != 0)
				{
					Fail(Token.Line, "the class " + Class.CppName + " has GENERATED_BODY() twice");
				}
				Class.BodyLine = Token.Line;
			}
			else if (Token.Is("UPROPERTY"))
			{
				ParseProperty(Class, Token);
			}
			else if (Token.Is("UFUNCTION"))
			{
				ParseFunction(Class, Token);
			}
			else if (Token.Is("UCLASS"))
			{
				Fail(Token.Line, "a UCLASS cannot be inside another class");
			}
		}
		Next();
		if (Class.BodyLine == 0)
		{
			Fail(Class.Line, "the class " + Class.CppName + " needs GENERATED_BODY() at the start of its body");
		}
	}

	void ParseProperty(FParsedClass& Class, const FToken& Mark)
	{
		FParsedProperty Property;
		Property.Description = Mark.Comment;
		for (const FSpecifier& Specifier : ParseSpecifiers(Mark))
		{
			constexpr std::array Editable = {"EditAnywhere", "EditDefaultsOnly", "EditInstanceOnly"};
			constexpr std::array Visible = {"VisibleAnywhere", "VisibleDefaultsOnly", "VisibleInstanceOnly"};
			constexpr std::array Ignored = {"Category", "meta", "SaveGame", "AdvancedDisplay", "Instanced"};
			const auto IsOneOf = [&Specifier](const auto& Names)
			{ return std::find(Names.begin(), Names.end(), Specifier.Name) != Names.end(); };
			if (IsOneOf(Editable))
			{
				Property.bEditable = true;
				Property.bVisible = true;
			}
			else if (IsOneOf(Visible))
			{
				Property.bVisible = true;
			}
			else if (Specifier.Name == "Transient")
			{
				Property.bTransient = true;
			}
			else if (Specifier.Name == "BlueprintReadOnly" || Specifier.Name == "BlueprintReadWrite")
			{
				Property.bBlueprintRead = true;
				Property.bBlueprintWrite = Specifier.Name == "BlueprintReadWrite";
			}
			else if (!IsOneOf(Ignored))
			{
				Fail(Specifier.Line, "UPROPERTY has no specifier called " + Specifier.Name);
			}
		}

		// "TObjectPtr<ADoor> Door = nullptr;": the name is the last word before the value or the end.
		const size_t Start = Index;
		int32 AngleDepth = 0;
		std::optional<std::string> Problem;
		while (Peek().Type != ETokenType::End && !Peek().Is(";") && !Peek().Is("=") && !Peek().Is("{") &&
			   !Peek().Is("}"))
		{
			const FToken& Token = Next();
			AngleDepth += Token.Is("<") ? 1 : 0;
			AngleDepth -= Token.Is(">") ? 1 : 0;
			if (Token.Is("static"))
			{
				Problem = "marks a static member, which cannot be a property";
			}
			else if (Token.Type == ETokenType::Identifier && AngleDepth == 0)
			{
				Property.Member = Token.Text;
				Property.Line = Token.Line;
			}
			else if (Token.Is("("))
			{
				Problem = "marks a function: only data members can be properties";
			}
			else if (Token.Is("["))
			{
				Problem = "marks an array, which cannot be a property";
			}
			else if (Token.Is(":"))
			{
				Problem = "marks a bit field, which cannot be a property: make it a bool";
			}
			else if (Token.Is(",") && AngleDepth == 0)
			{
				Problem = "marks several members at once: give each its own";
			}
		}
		const bool bIsBool = Tokens[Start].Is("bool");
		// The value, if it has one, up to the end of the member.
		while (Peek().Type != ETokenType::End && !Peek().Is(";") && !Peek().Is("}"))
		{
			if (Peek().Is("{") || Peek().Is("("))
			{
				SkipBrackets();
			}
			else
			{
				Next();
			}
		}
		if (Property.Member.empty() && !Problem)
		{
			Problem = "must be directly before a data member";
		}
		if (Problem)
		{
			Fail(Mark.Line, "this UPROPERTY " + *Problem);
			return;
		}
		Property.Name = Property.Member;
		Property.Name = WithoutPrefix(Property.Name, bIsBool);
		const bool bRepeated =
			std::any_of(Class.Properties.begin(),
						Class.Properties.end(),
						[&Property](const FParsedProperty& Other) { return Other.Name == Property.Name; });
		if (bRepeated)
		{
			Fail(Property.Line, "the class " + Class.CppName + " has two properties called " + Property.Name);
			return;
		}
		Class.Properties.push_back(std::move(Property));
	}

	/** Reads "virtual const FVector& GetPlace(float Time = 0.0f) const override;", up to its body or its end. */
	void ParseFunction(FParsedClass& Class, const FToken& Mark)
	{
		FParsedFunction Function;
		Function.Description = Mark.Comment;
		for (const FSpecifier& Specifier : ParseSpecifiers(Mark))
		{
			constexpr std::array Ignored = {"Category", "meta", "Exec", "CallInEditor"};
			if (Specifier.Name == "BlueprintCallable" || Specifier.Name == "BlueprintPure")
			{
				Function.bCallable = true;
				Function.bPure = Function.bPure || Specifier.Name == "BlueprintPure";
			}
			else if (Specifier.Name == "BlueprintImplementableEvent")
			{
				Function.bEvent = true;
			}
			else if (std::find(Ignored.begin(), Ignored.end(), Specifier.Name) == Ignored.end())
			{
				Fail(Specifier.Line, "UFUNCTION has no specifier called " + Specifier.Name);
			}
		}
		if (!Function.bCallable && !Function.bEvent)
		{
			return;
		}
		// What is before the brackets: words that say nothing of its type, the type, and the name.
		std::string Problem;
		std::vector<const FToken*> Words;
		while (Peek().Type != ETokenType::End && !Peek().Is("(") && !Peek().Is(";") && !Peek().Is("}") &&
			   !Peek().Is("{"))
		{
			const FToken& Token = Next();
			constexpr std::array Skipped = {"virtual", "inline", "constexpr", "FORCEINLINE"};
			if (Token.Is("static"))
			{
				Problem = "marks a static function, which has no object";
			}
			else if (Token.Is("["))
			{
				// [[nodiscard]]
				while (Peek().Type != ETokenType::End && !Peek().Is("]"))
				{
					Next();
				}
				Next();
				Next();
			}
			else if (std::find(Skipped.begin(), Skipped.end(), Token.Text) == Skipped.end())
			{
				Words.push_back(&Token);
			}
		}
		if (!Peek().Is("(") || Words.size() < 2 || Words.back()->Type != ETokenType::Identifier)
		{
			Fail(Mark.Line, "this UFUNCTION must be directly before a function");
			return;
		}
		Function.Name = Words.back()->Text;
		Function.Line = Words.back()->Line;
		Words.pop_back();
		Function.ResultType = JoinTokens(Words);
		ParseParameters(Function, Problem);
		while (Peek().Type == ETokenType::Identifier)
		{
			Function.bConst = Next().Is("const") || Function.bConst;
		}
		if (Function.bEvent && Function.ResultType != "void")
		{
			Problem = "marks an event that returns something, which a Blueprint cannot do";
		}
		else if (Function.bEvent && !Peek().Is(";"))
		{
			Problem = "marks an event with a body: a Blueprint says what happens then";
		}
		const bool bRepeated =
			std::any_of(Class.Functions.begin(),
						Class.Functions.end(),
						[&Function](const FParsedFunction& Other) { return Other.Name == Function.Name; });
		if (Problem.empty() && bRepeated)
		{
			Problem = "marks a second function called " + Function.Name + ", which Blueprints could not tell apart";
		}
		if (!Problem.empty())
		{
			Fail(Mark.Line, "this UFUNCTION " + Problem);
			return;
		}
		Class.Functions.push_back(std::move(Function));
	}

	/** Reads "(const FVector& Location, float Scale = 1.0f)". */
	void ParseParameters(FParsedFunction& Function, std::string& OutProblem)
	{
		Next();
		while (Peek().Type != ETokenType::End && !Peek().Is(")"))
		{
			std::vector<const FToken*> Words;
			std::vector<const FToken*> Default;
			bool bHasDefault = false;
			int32 Depth = 0;
			while (Peek().Type != ETokenType::End && !(Depth == 0 && (Peek().Is(",") || Peek().Is(")"))))
			{
				const FToken& Token = Next();
				Depth += Token.Is("<") || Token.Is("(") || Token.Is("{") ? 1 : 0;
				Depth -= Token.Is(">") || Token.Is(")") || Token.Is("}") ? 1 : 0;
				if (Token.Is("=") && Depth == 0)
				{
					bHasDefault = true;
					continue;
				}
				(bHasDefault ? Default : Words).push_back(&Token);
			}
			if (Peek().Is(","))
			{
				Next();
			}
			FParsedParameter Parameter;
			// "const float" has no name either, but nothing tells that from a type called const.
			if (Words.size() < 2 || Words.back()->Type != ETokenType::Identifier ||
				Words[Words.size() - 2]->Is("const"))
			{
				OutProblem = "marks a function with a parameter without a name";
			}
			else
			{
				Parameter.CppName = Words.back()->Text;
				Words.pop_back();
			}
			Parameter.Type = JoinTokens(Words);
			Parameter.Name = WithoutPrefix(Parameter.CppName, Parameter.Type == "bool");
			Parameter.Default = JoinTokens(Default);
			for (const FToken* const Token : Default)
			{
				constexpr std::array Known = {
					"true", "false", "nullptr", "FVector", "FVector2D", "FVector4", "FRotator", "FQuat", "FString"};
				if (Token->Type == ETokenType::Identifier &&
					std::find(Known.begin(), Known.end(), Token->Text) == Known.end())
				{
					OutProblem = "marks a function whose parameter " + Parameter.CppName + " is " +
								 std::string(Token->Text) +
								 " by default, which Blueprints do not know: write it as numbers";
				}
			}
			Function.Parameters.push_back(std::move(Parameter));
		}
		Next();
	}

	/** "Open" for a bool called bOpen. */
	static std::string WithoutPrefix(const std::string& Name, bool bIsBool)
	{
		const bool bHasPrefix =
			bIsBool && Name.size() >= 2 && Name[0] == 'b' && std::isupper(static_cast<unsigned char>(Name[1])) != 0;
		return bHasPrefix ? Name.substr(1) : Name;
	}

	/** As code again, with spaces only where they are needed. */
	static std::string JoinTokens(const std::vector<const FToken*>& Joined)
	{
		std::string Code;
		for (const FToken* const Token : Joined)
		{
			const bool bWords = !Code.empty() && IsIdentifierPart(Code.back()) && IsIdentifierPart(Token->Text.front());
			Code += (bWords ? " " : "") + std::string(Token->Text);
		}
		return Code;
	}

	std::vector<FToken> Tokens;
	size_t Index = 0;
	FParsedHeader& Header;
};
} // namespace

FParsedHeader ParseHeader(std::string_view Text, const std::string& FileName)
{
	FParsedHeader Header;
	std::vector<FInclude> Includes;
	FHeaderParser(FTokenizer(Text).Run(Includes), Header).Run();
	if (Header.Classes.empty())
	{
		return Header;
	}
	// GENERATED_BODY stands for what the generated header defines, so without it the compiler's errors make no sense.
	const std::string Expected = FileName.substr(0, FileName.find_last_of('.')) + ".generated.h";
	const auto Found =
		std::find_if(Includes.begin(),
					 Includes.end(),
					 [&Expected](const FInclude& Include)
					 {
						 const size_t Slash = Include.File.find_last_of('/');
						 return Include.File.substr(Slash == std::string::npos ? 0 : Slash + 1) == Expected;
					 });
	if (Found == Includes.end())
	{
		Header.Errors.push_back({Header.Classes.front().Line,
								 "a header with a UCLASS must include \"" + Expected + "\", after its other includes"});
	}
	else if (Found + 1 != Includes.end())
	{
		Header.Errors.push_back({Found->Line, "\"" + Expected + "\" must be the last include of the header"});
	}
	return Header;
}

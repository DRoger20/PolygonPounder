#include "Core/ImageData.h"

#include <algorithm>
#include <cmath>

namespace
{
/** The mean of a square of the image, whose sides may lie within pixels; beside the image there is nothing. */
FColor8 SampleSquare(const FImageData& Image, double Left, double Top, double Side)
{
	double Color[3] = {0.0, 0.0, 0.0};
	double Alpha = 0.0;
	const int64 LastX = std::min<int64>(static_cast<int64>(std::ceil(Left + Side)), Image.Width);
	const int64 LastY = std::min<int64>(static_cast<int64>(std::ceil(Top + Side)), Image.Height);
	for (int64 Y = std::max<int64>(static_cast<int64>(std::floor(Top)), 0); Y < LastY; ++Y)
	{
		const double Rows =
			std::min<double>(static_cast<double>(Y) + 1.0, Top + Side) - std::max<double>(static_cast<double>(Y), Top);
		for (int64 X = std::max<int64>(static_cast<int64>(std::floor(Left)), 0); X < LastX; ++X)
		{
			const double Columns = std::min<double>(static_cast<double>(X) + 1.0, Left + Side) -
								   std::max<double>(static_cast<double>(X), Left);
			const FColor8 Pixel = Image.GetPixel(static_cast<uint32>(X), static_cast<uint32>(Y));
			// What cannot be seen must not colour what can.
			const double Weight = Rows * Columns * Pixel.A;
			Color[0] += Weight * Pixel.R;
			Color[1] += Weight * Pixel.G;
			Color[2] += Weight * Pixel.B;
			Alpha += Weight;
		}
	}
	if (Alpha <= 0.0)
	{
		return FColor8{0, 0, 0, 0};
	}
	const auto ToByte = [](double Value) { return static_cast<uint8>(std::clamp(std::lround(Value), 0l, 255l)); };
	return FColor8{
		ToByte(Color[0] / Alpha), ToByte(Color[1] / Alpha), ToByte(Color[2] / Alpha), ToByte(Alpha / (Side * Side))};
}
} // namespace

bool FImageData::IsValid() const
{
	return Width > 0 && Height > 0 && Pixels.size() == static_cast<size_t>(Width) * Height * 4;
}

FColor8 FImageData::GetPixel(uint32 X, uint32 Y) const
{
	if (X >= Width || Y >= Height)
	{
		return FColor8{0, 0, 0, 0};
	}
	const size_t Offset = (static_cast<size_t>(Y) * Width + X) * 4;
	return FColor8{Pixels[Offset], Pixels[Offset + 1], Pixels[Offset + 2], Pixels[Offset + 3]};
}

void FImageData::SetPixel(uint32 X, uint32 Y, const FColor8& Color)
{
	if (X >= Width || Y >= Height)
	{
		return;
	}
	const size_t Offset = (static_cast<size_t>(Y) * Width + X) * 4;
	Pixels[Offset] = Color.R;
	Pixels[Offset + 1] = Color.G;
	Pixels[Offset + 2] = Color.B;
	Pixels[Offset + 3] = Color.A;
}

uint32 FImageData::GetFullMipCount() const
{
	uint32 Count = 1;
	for (uint32 Size = std::max(Width, Height); Size > 1; Size /= 2)
	{
		++Count;
	}
	return Width == 0 || Height == 0 ? 0 : Count;
}

FImageData FImageData::CreateSolid(uint32 Width, uint32 Height, const FColor8& Color)
{
	FImageData Image;
	Image.Width = Width;
	Image.Height = Height;
	Image.Pixels.resize(static_cast<size_t>(Width) * Height * 4);
	for (uint32 Y = 0; Y < Height; ++Y)
	{
		for (uint32 X = 0; X < Width; ++X)
		{
			Image.SetPixel(X, Y, Color);
		}
	}
	return Image;
}

FImageData
FImageData::CreateCheckerboard(uint32 Width, uint32 Height, uint32 Cell, const FColor8& ColorA, const FColor8& ColorB)
{
	Cell = std::max(Cell, 1u);
	FImageData Image = CreateSolid(Width, Height, ColorA);
	for (uint32 Y = 0; Y < Height; ++Y)
	{
		for (uint32 X = 0; X < Width; ++X)
		{
			const bool bOdd = ((X / Cell) + (Y / Cell)) % 2 == 1;
			Image.SetPixel(X, Y, bOdd ? ColorB : ColorA);
		}
	}
	return Image;
}

std::vector<FImageData> GenerateMipChain(const FImageData& Base)
{
	std::vector<FImageData> Chain;
	if (!Base.IsValid())
	{
		return Chain;
	}

	const FImageData* Source = &Base;
	while (Source->Width > 1 || Source->Height > 1)
	{
		FImageData Next;
		Next.Width = std::max(Source->Width / 2, 1u);
		Next.Height = std::max(Source->Height / 2, 1u);
		Next.Pixels.resize(static_cast<size_t>(Next.Width) * Next.Height * 4);

		for (uint32 Y = 0; Y < Next.Height; ++Y)
		{
			for (uint32 X = 0; X < Next.Width; ++X)
			{
				const uint32 X0 = std::min(X * 2, Source->Width - 1);
				const uint32 X1 = std::min(X * 2 + 1, Source->Width - 1);
				const uint32 Y0 = std::min(Y * 2, Source->Height - 1);
				const uint32 Y1 = std::min(Y * 2 + 1, Source->Height - 1);
				const FColor8 Taps[4] = {Source->GetPixel(X0, Y0),
										 Source->GetPixel(X1, Y0),
										 Source->GetPixel(X0, Y1),
										 Source->GetPixel(X1, Y1)};

				uint32 R = 0;
				uint32 G = 0;
				uint32 B = 0;
				uint32 A = 0;
				for (const FColor8& Tap : Taps)
				{
					R += Tap.R;
					G += Tap.G;
					B += Tap.B;
					A += Tap.A;
				}
				// Rounded average of four samples.
				Next.SetPixel(X,
							  Y,
							  FColor8{static_cast<uint8>((R + 2) / 4),
									  static_cast<uint8>((G + 2) / 4),
									  static_cast<uint8>((B + 2) / 4),
									  static_cast<uint8>((A + 2) / 4)});
			}
		}
		Chain.push_back(std::move(Next));
		Source = &Chain.back();
	}
	return Chain;
}

FImageData MakeSquareImage(const FImageData& Image, uint32 Size)
{
	if (!Image.IsValid() || Size == 0)
	{
		return FImageData{};
	}
	const uint32 LongSide = std::max(Image.Width, Image.Height);
	const double Left = (static_cast<double>(Image.Width) - LongSide) / 2.0;
	const double Top = (static_cast<double>(Image.Height) - LongSide) / 2.0;
	const double Side = static_cast<double>(LongSide) / Size;
	FImageData Square = FImageData::CreateSolid(Size, Size, FColor8{0, 0, 0, 0});
	for (uint32 Y = 0; Y < Size; ++Y)
	{
		for (uint32 X = 0; X < Size; ++X)
		{
			Square.SetPixel(X, Y, SampleSquare(Image, Left + X * Side, Top + Y * Side, Side));
		}
	}
	return Square;
}

#include "SomaLiquidLooksCommandlet.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionObjectBounds.h"
#include "Materials/MaterialExpressionObjectPositionWS.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionPreviousFrameSwitch.h"
#include "Materials/MaterialExpressionPreSkinnedNormal.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTextureSampleParameterVolume.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionTransformPosition.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexTangentWS.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/PackageName.h"
#include "SomaLiquidHall.h"
#include "SomaLiquidMaterials.h"
#include "SomaLiquids.h"
#include "SomaLiquidLog.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

namespace
{
	/**
	 * The numbers of the hall that metals mirror where the engine has no mirrors (USomaLiquidHall), one place for all of them. Made if it isn't there yet, and otherwise left as it is: the materials know each of its numbers by an id, so that a new one
	 * would have to be told to every material that reads it.
	 */
	UMaterialParameterCollection* SomaLiquidLooksHall()
	{
		static const TCHAR* const Name = TEXT("/SomaLiquid/Liquid/MPC_SomaLiquidHall");
		if (FPackageName::DoesPackageExist(Name))
		{
			return LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/SomaLiquid/Liquid/MPC_SomaLiquidHall.MPC_SomaLiquidHall"));
		}
		UPackage* Package = CreatePackage(Name);
		UMaterialParameterCollection* Made = NewObject<UMaterialParameterCollection>(Package, TEXT("MPC_SomaLiquidHall"), RF_Public | RF_Standalone);
		Made->PreEditChange(nullptr);
		const USomaLiquidHall* AsItComes = GetDefault<USomaLiquidHall>();
		const TPair<const TCHAR*, FLinearColor> Numbers[] =
		{
			{ TEXT("HallIs"), FLinearColor(0.f, AsItComes->Bright, AsItComes->Far, AsItComes->Slab) },
			{ TEXT("HallOf"), FLinearColor(AsItComes->Stone, AsItComes->Haze, 0.f, 0.f) },
		};
		for (const TPair<const TCHAR*, FLinearColor>& Each : Numbers)
		{
			FCollectionVectorParameter& Number = Made->VectorParameters.AddDefaulted_GetRef();
			Number.ParameterName = Each.Key;
			Number.DefaultValue = Each.Value;
		}
		Made->PostEditChange();
		FAssetRegistryModule::AssetCreated(Made);
		Package->MarkPackageDirty();
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		const FString Filename = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension());
		if (!UPackage::SavePackage(Package, Made, *Filename, SaveArgs))
		{
			UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: could not save '%s'"), *Filename);
			return nullptr;
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("SomaLiquidLooks: saved %s"), *Filename);
		return Made;
	}

	/** One material being put together: what its nodes read, each made once and found again by its name. */
	struct FSomaLiquidLooksGraph
	{
		UMaterial* Material = nullptr;
		TMap<FName, UMaterialExpression*> Nodes;
		/** For several liquids drawn as one: a number of the look is not a parameter but a blend of theirs (Blended). */
		bool bMixed = false;
		/** For a metal: solid (Solid). */
		bool bSolid = false;
		/** For a column of two looks: a number of the look is between those of both (Between). */
		bool bTwoLooks = false;

		template <typename T>
		T* Add()
		{
			T* Fresh = NewObject<T>(Material);
			Material->GetExpressionCollection().AddExpression(Fresh);
			return Fresh;
		}

		/**
		 * A number of the look, or a colour of it, for several liquids drawn as one: each point of what is drawn says with
		 * its second to fifth texture coordinates how much of it is of each of eight liquids, and the texture "Looks" has a
		 * row for each with all the numbers of its look (USomaLiquidMaterials::PlaceOf).
		 */
		UMaterialExpression* Blended(FName Number, bool bColour, int32 Texel, int32 Part)
		{
			const auto Once = [this](const FString& Name, TFunctionRef<UMaterialExpression*()> Made)
			{
				UMaterialExpression** Had = Nodes.Find(FName(*Name));
				return Had ? *Had : Nodes.Add(FName(*Name), Made());
			};
			UMaterialExpression* Four = Once(FString::Printf(TEXT("LooksTexel%d"), Texel), [this, Texel, &Once]() -> UMaterialExpression*
			{
				UMaterialExpressionCustom* Custom = Add<UMaterialExpressionCustom>();
				Custom->OutputType = CMOT_Float4;
				Custom->Inputs.Reset();
				static const TCHAR* const Shares[4] = { TEXT("A"), TEXT("B"), TEXT("C"), TEXT("D") };
				for (int32 n = 0; n < 4; ++n)
				{
					UMaterialExpression* Pair = Once(FString::Printf(TEXT("LooksShare%d"), n), [this, n]() -> UMaterialExpression*
					{
						UMaterialExpressionTextureCoordinate* Said = Add<UMaterialExpressionTextureCoordinate>();
						Said->CoordinateIndex = 1 + n;
						return Said;
					});
					FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
					Input.InputName = Shares[n];
					Input.Input.Connect(0, Pair);
				}
				UMaterialExpression* Table = Once(TEXT("LooksTable"), [this]() -> UMaterialExpression*
				{
					UMaterialExpressionTextureObjectParameter* Given = Add<UMaterialExpressionTextureObjectParameter>();
					Given->ParameterName = TEXT("Looks");
					Given->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
					Given->AutoSetSampleType();
					return Given;
				});
				FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
				Input.InputName = TEXT("Looks");
				Input.Input.Connect(0, Table);
				Custom->Code = FString::Printf(TEXT(
					"const float Much[8] = { A.x, A.y, B.x, B.y, C.x, C.y, D.x, D.y };\n"
					"float4 Sum = 0.0;\n"
					"float All = 0.0;\n"
					"[unroll] for (int k = 0; k < 8; ++k)\n"
					"{\n"
					"	[branch] if (Much[k] > 0.002)\n"
					"	{\n"
					"		Sum += Much[k] * Looks.Load(int3(%d, k, 0));\n"
					"		All += Much[k];\n"
					"	}\n"
					"}\n"
					"return Sum / max(All, 0.0001);"), Texel);
				return Custom;
			});
			UMaterialExpressionComponentMask* Mask = Add<UMaterialExpressionComponentMask>();
			Mask->Input.Connect(0, Four);
			Mask->R = bColour || Part == 0;
			Mask->G = bColour || Part == 1;
			Mask->B = bColour || Part == 2;
			Mask->A = !bColour && Part == 3;
			return Mask;
		}

		/** Between a number, or a colour, of a column's second look (a parameter of its name with "Second" before it) and that of its first: by the red of the vertex colour, which is 1 where it has the first, or by a node "Keeps" (SomaLiquidLooksKeeps). */
		UMaterialExpression* Between(UMaterialExpression* First, FName Name)
		{
			const FName Its(*(TEXT("Second") + Name.ToString()));
			UMaterialExpression* Second = nullptr;
			if (const UMaterialExpressionVectorParameter* const Colour = Cast<UMaterialExpressionVectorParameter>(First))
			{
				UMaterialExpressionVectorParameter* Given = Add<UMaterialExpressionVectorParameter>();
				Given->ParameterName = Its;
				Given->DefaultValue = Colour->DefaultValue;
				Given->Group = TEXT("Second look");
				Second = Given;
			}
			else
			{
				UMaterialExpressionScalarParameter* Given = Add<UMaterialExpressionScalarParameter>();
				Given->ParameterName = Its;
				Given->DefaultValue = CastChecked<UMaterialExpressionScalarParameter>(First)->DefaultValue;
				Given->Group = TEXT("Second look");
				Second = Given;
			}
			int32 Red = 0;
			UMaterialExpression* const Told = Source(Nodes.Contains(TEXT("Keeps")) ? TEXT("Keeps") : TEXT("ToldR"), Red);
			UMaterialExpressionLinearInterpolate* Is = Add<UMaterialExpressionLinearInterpolate>();
			Is->A.Connect(0, Second);
			Is->B.Connect(0, First);
			Is->Alpha.Connect(Red, Told);
			return Is;
		}

		/** From here on that is read under a name which lies between the parameter that is there now and one of the second look (Between). */
		void HasBoth(FName Read, FName Name)
		{
			Nodes[Read] = Between(Nodes[Read], Name);
		}

		/**
		 * What a node reads under a name, and which of its outputs. "Faces": the way the surface faces; "Looks": the
		 * way to the eye; "World": the place in the world; "T": the time; "Said": the first texture coordinates;
		 * "Among": the last ones that the skin of a liquid with veins has, where among them it lies (a pool's own node is put under that name);
		 * "ToldR", "ToldG", "ToldB", "ToldA": a part of the vertex colour; "Middle" and "Half": the middle of the box round all of what is drawn, in the world as the picture has it, and half of how large that is; "HallIs" and "HallOf": the numbers of
		 * the hall that metals mirror (SomaLiquidLooksHall). Any other name is a parameter: a number
		 * or a colour of FSomaLiquidLook, starting as the look comes; or, if the look has none of that name, a
		 * number that the one who draws sets ("Wet": 0; "RidesShow": 1).
		 */
		UMaterialExpression* Source(FName Name, int32& OutIndex)
		{
			OutIndex = 0;
			const FString Text = Name.ToString();
			if (Text.Len() == 5 && Text.StartsWith(TEXT("Told")))
			{
				int32 Part = 0;
				FString(TEXT("RGBA")).FindChar(Text[4], Part);
				OutIndex = 1 + Part;
				Name = TEXT("Told");
			}
			if (UMaterialExpression** Had = Nodes.Find(Name))
			{
				return *Had;
			}
			UMaterialExpression* Fresh = nullptr;
			if (Name == TEXT("Faces"))
			{
				Fresh = Add<UMaterialExpressionVertexNormalWS>();
			}
			else if (Name == TEXT("Looks"))
			{
				Fresh = Add<UMaterialExpressionCameraVectorWS>();
			}
			else if (Name == TEXT("World"))
			{
				Fresh = Add<UMaterialExpressionWorldPosition>();
			}
			else if (Name == TEXT("T"))
			{
				Fresh = Add<UMaterialExpressionTime>();
			}
			else if (Name == TEXT("Said"))
			{
				Fresh = Add<UMaterialExpressionTextureCoordinate>();
			}
			else if (Name == TEXT("Among"))
			{
				// (where several liquids are drawn as one, those before it say how much is of each of them)
				UMaterialExpressionTextureCoordinate* Given = Add<UMaterialExpressionTextureCoordinate>();
				Given->CoordinateIndex = bMixed ? 5 : 1;
				Fresh = Given;
			}
			else if (Name == TEXT("Told"))
			{
				Fresh = Add<UMaterialExpressionVertexColor>();
			}
			else if (Name == TEXT("Middle"))
			{
				UMaterialExpressionObjectPositionWS* Given = Add<UMaterialExpressionObjectPositionWS>();
				Given->OriginType = EPositionOrigin::CameraRelative;
				Fresh = Given;
			}
			else if (Name == TEXT("Half"))
			{
				Fresh = Add<UMaterialExpressionObjectBounds>();
			}
			else if (Name == TEXT("HallIs") || Name == TEXT("HallOf"))
			{
				UMaterialExpressionCollectionParameter* Given = Add<UMaterialExpressionCollectionParameter>();
				Given->Collection = SomaLiquidLooksHall();
				Given->ParameterName = Name;
				Given->ParameterId = Given->Collection ? Given->Collection->GetParameterId(Name) : FGuid();
				Fresh = Given;
			}
			else
			{
				const FSomaLiquidLook AsItComes;
				const FProperty* Found = FSomaLiquidLook::StaticStruct()->FindPropertyByName(Name);
				if (int32 Texel = 0, Part = 0; bMixed && USomaLiquidMaterials::PlaceOf(Name, Texel, Part))
				{
					Fresh = Blended(Name, CastField<FStructProperty>(Found) != nullptr, Texel, Part);
				}
				else if (const FStructProperty* Colour = CastField<FStructProperty>(Found); Colour && Colour->Struct == TBaseStructure<FLinearColor>::Get())
				{
					UMaterialExpressionVectorParameter* Given = Add<UMaterialExpressionVectorParameter>();
					Given->ParameterName = Name;
					Given->DefaultValue = *Colour->ContainerPtrToValuePtr<FLinearColor>(&AsItComes);
					Given->Group = TEXT("Look");
					Fresh = Given;
				}
				else
				{
					const FFloatProperty* Number = CastField<FFloatProperty>(Found);
					UMaterialExpressionScalarParameter* Given = Add<UMaterialExpressionScalarParameter>();
					Given->ParameterName = Name;
					Given->DefaultValue = Number ? Number->GetPropertyValue_InContainer(&AsItComes) : Name == TEXT("RidesShow") ? 1.f : 0.f;
					Given->Group = Number ? TEXT("Look") : TEXT("Drawn");
					Fresh = Given;
				}
				if (bTwoLooks && (Found || Name == TEXT("LitDeep")))
				{
					Fresh = Between(Fresh, Name);
				}
			}
			Nodes.Add(Name, Fresh);
			return Fresh;
		}

		/**
		 * How much of a metal what is loose is drawn as: seven tenths of what its look says. A mirror is all that is round it and nothing of its own, and what the engine finds round a thing as
		 * small as a drop, close to what that lies on, is mostly nothing: drops of quicksilver were black specks in bright daylight. The rest is lit as a dull thing is, so that they are grey with a glint.
		 * (Most of that was the engine's water, which mirrors nothing where something is close behind it: what is solid is all the metal that its look says.)
		 */
		UMaterialExpression* LooseMetal()
		{
			if (bSolid)
			{
				return Parameter(TEXT("Metal"));
			}
			UMaterialExpressionMultiply* Most = Add<UMaterialExpressionMultiply>();
			Most->A.Connect(0, Parameter(TEXT("Metal")));
			Most->ConstB = 0.7f;
			return Most;
		}

		/** A node of code. Each of what it reads is a name for Source, or "<name in the code>=<name for Source>". */
		UMaterialExpressionCustom* Code(ECustomMaterialOutputType Type, std::initializer_list<const TCHAR*> Reads, const FString& Text)
		{
			UMaterialExpressionCustom* Custom = Add<UMaterialExpressionCustom>();
			Custom->OutputType = Type;
			Custom->Inputs.Reset();
			for (const TCHAR* Read : Reads)
			{
				FString As = Read, From = Read;
				FString(Read).Split(TEXT("="), &As, &From);
				int32 Index = 0;
				UMaterialExpression* Given = Source(FName(*From), Index);
				FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
				Input.InputName = FName(*As);
				Input.Input.Connect(Index, Given);
			}
			Custom->Code = Text;
			return Custom;
		}

		UMaterialExpression* Parameter(const TCHAR* Name)
		{
			int32 Index = 0;
			return Source(FName(Name), Index);
		}

		/** For a metal: a solid material, as much of a metal as the look says, or all of it if nobody says anything. (What is painted on the ground, a stain or a footprint, isn't painted over it, as it isn't over the engine's water.) */
		void Solid()
		{
			bSolid = true;
			Material->SetShadingModel(MSM_DefaultLit);
			Material->MaterialDecalResponse = MDR_None;
			CastChecked<UMaterialExpressionScalarParameter>(Parameter(TEXT("Metal")))->DefaultValue = 1.f;
		}

		/** Sets a usage flag by its name (they are bit fields: set as properties). */
		void UsedWith(const TCHAR* Flag)
		{
			if (const FBoolProperty* Usage = FindFProperty<FBoolProperty>(UMaterial::StaticClass(), Flag))
			{
				Usage->SetPropertyValue_InContainer(Material, true);
			}
		}
	};

	/** A new material of a name in the plugin's content. */
	FSomaLiquidLooksGraph SomaLiquidLooksBegin(const TCHAR* Name)
	{
		const FString PackageName = FString(TEXT("/SomaLiquid/Liquid/")) + Name;
		UPackage* Package = CreatePackage(*PackageName);
		Package->FullyLoad();
		FSomaLiquidLooksGraph Graph;
		Graph.Material = NewObject<UMaterial>(Package, FName(Name), RF_Public | RF_Standalone);
		return Graph;
	}

	bool SomaLiquidLooksSave(FSomaLiquidLooksGraph& Graph)
	{
		UMaterial* Material = Graph.Material;
		Material->PreEditChange(nullptr);
		Material->PostEditChange();
		UPackage* Package = Material->GetOutermost();
		FAssetRegistryModule::AssetCreated(Material);
		Package->MarkPackageDirty();
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (!UPackage::SavePackage(Package, Material, *Filename, SaveArgs))
		{
			UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: could not save '%s'"), *Filename);
			return false;
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("SomaLiquidLooks: saved %s (%d nodes)"), *Filename, Material->GetExpressionCollection().Expressions.Num());
		return true;
	}

	/**
	 * The colours of a thin film, for what a liquid leaves on skin (the coat and the beads): they go round with the
	 * angle the skin is seen at, and drift slowly over it. Faces: the way the surface faces; Looks: the way to the
	 * eye; At: where, in the world (cm); T: the time.
	 */
	const TCHAR* const SomaLiquidLooksFilmSheen = TEXT(
		"float3 N = normalize(Faces);\n"
		"float F = 1.0 - saturate(abs(dot(N, normalize(Looks))));\n"
		"float3 P = At * 0.01;\n"
		"float Drift = sin(P.x * 5.3 + P.z * 3.1 + T * 0.21) * sin(P.y * 4.7 - P.z * 2.3 - T * 0.17) + 0.5 * sin((P.x + P.y + P.z) * 7.9 + T * 0.13);\n"
		"float3 Rainbow = 0.5 + 0.5 * cos(6.2831853 * (F * 1.25 + Drift * 0.2 + float3(0.0, 0.33, 0.67)));\n"
		"float Much = lerp(0.3, 1.0, pow(F, 1.2));\n");

	/**
	 * Of the colours of a sheen (Rainbow) so much as SheenOwn says goes over into shades of the liquid's own, in the same bands: from its colour seen straight on to that seen slantwise (the names of those two). A clear liquid of a
	 * colour keeps it then with a lamp right beside it, where all that a film of oil on water has is pink, yellow and green.
	 */
	FString SomaLiquidLooksSheenOwn(const TCHAR* Straight, const TCHAR* Slant)
	{
		return FString(TEXT("Rainbow = lerp(Rainbow, lerp(")) + Straight + TEXT(", ") + Slant + TEXT(", Rainbow.g), SheenOwn);\n");
	}

	/**
	 * How much of what is seen at a point is a vein, for a liquid that has some (0 to 1). Among: the two numbers by which the
	 * liquid's skin says where the point lies among its veins (SomaFluidVeins.h). A vein is drawn wherever the one or the other
	 * passes a certain value, as wide as VeinsWide is of VeinsApart, and no thinner than a point of the picture. It wavers and is now
	 * thicker, now thinner. None passes 0: where what has been stirred comes from all sides of the stone at once, that is what is left of it. Veined: 1 where the
	 * skin says so at all.
	 */
	const TCHAR* const SomaLiquidLooksVein = TEXT(
		"float2 Gx = DDX(Among), Gy = DDY(Among);\n"
		"float Much = 0.0;\n"
		"[branch] if (Veins * Veined > 0.001)\n"
		"{\n"
		"	float A = Among.x, B = Among.y;\n"
		"	float3 Wide = (0.55 * VeinsWide / max(VeinsApart, 0.01)) * float3(0.55 + 0.75 * smoothstep(-0.5, 0.6, B), 0.6, 0.4);\n"
		"	float3 X = float3(A + 0.05 * sin(11.0 * B + 3.1) + 0.02 * sin(23.0 * B + 7.0 * A) - 0.34, B + 0.05 * sin(13.0 * A + 1.7) + 0.015 * sin(29.0 * A - 5.0 * B) + 0.36, 0.7 * (A - B) + 0.03 * sin(17.0 * (A + B)) - 0.55);\n"
		"	float3 ByA = float3(1.0 + 0.14 * cos(23.0 * B + 7.0 * A), 0.65 * cos(13.0 * A + 1.7) + 0.435 * cos(29.0 * A - 5.0 * B), 0.7 + 0.51 * cos(17.0 * (A + B)));\n"
		"	float3 ByB = float3(0.55 * cos(11.0 * B + 3.1) + 0.46 * cos(23.0 * B + 7.0 * A), 1.0 - 0.075 * cos(29.0 * A - 5.0 * B), -0.7 + 0.51 * cos(17.0 * (A + B)));\n"
		"	float3 OnX = ByA * Gx.x + ByB * Gx.y, OnY = ByA * Gy.x + ByB * Gy.y;\n"
		"	float3 Drawn = sqrt(Wide * Wide + 0.5 * (OnX * OnX + OnY * OnY));\n"
		"	float3 Line = exp(-(X * X) / (Drawn * Drawn)) * (Wide / Drawn), Round = exp(-abs(X) / (3.0 * Drawn)) * (Wide / Drawn);\n"
		"	float Clouds = smoothstep(0.1, 0.9, 0.5 + 0.5 * sin(4.0 * A + 2.1) * sin(3.0 * B + 0.7));\n"
		"	Much = dot(Line, float3(0.85, 0.7, 0.5)) + dot(Round, float3(0.3, 0.22, 0.16)) + 0.28 * Clouds;\n"
		"}\n"
		"return saturate(Veins * Much);");

	/**
	 * The two numbers of a point in a pool (Among, above). A pool's liquid stays where it is, so they go by where in the pool the point lies (At, in metres):
	 * two rows of waves, bent by other waves, as in a slab cut out of the stone. A pool is seen from further off than a string,
	 * and its veins are three times as far apart. They creep round one another by a hand's breadth in a minute.
	 */
	const TCHAR* const SomaLiquidLooksPoolAmong = TEXT(
		"float2 Its = 0.0;\n"
		"[branch] if (Veins > 0.001)\n"
		"{\n"
		"	float2 P = At * (60.0 / max(VeinsApart, 0.01));\n"
		"	float Goes = T * 0.02;\n"
		"	float2 Q = P + float2(1.4 * sin(0.43 * P.y + 0.21 * P.x + 1.3 + Goes) + 0.4 * sin(1.31 * P.y - 0.77 * P.x + 2.9), 1.4 * sin(0.37 * P.x - 0.19 * P.y + 4.1 - Goes) + 0.4 * sin(1.19 * P.x + 0.83 * P.y + 0.6));\n"
		"	Q += 0.2 * float2(sin(2.9 * Q.y + 0.4), sin(2.7 * Q.x + 3.3));\n"
		"	Its = float2(0.65 * sin(0.7 * Q.x + 0.45 * Q.y) + 0.35 * sin(0.31 * Q.x - 0.57 * Q.y + 2.0), 0.65 * sin(0.53 * Q.y + 0.86 * Q.x + 1.0) + 0.35 * sin(0.61 * Q.y - 0.23 * Q.x + 5.0));\n"
		"}\n"
		"return Its;");

	/** Puts how much of a point is a vein under the name "Vein", for what gives the liquid its colour and for what says how much of that is seen. bPool: for a pool, whose skin says nothing of veins. */
	void SomaLiquidLooksVeins(FSomaLiquidLooksGraph& Graph, bool bPool)
	{
		if (bPool)
		{
			UMaterialExpressionConstant* Always = Graph.Add<UMaterialExpressionConstant>();
			Always->R = 1.f;
			Graph.Nodes.Add(TEXT("Veined"), Always);
			Graph.Nodes.Add(TEXT("Among"), Graph.Code(CMOT_Float2, { TEXT("At=Said"), TEXT("T"), TEXT("Veins"), TEXT("VeinsApart") }, SomaLiquidLooksPoolAmong));
		}
		Graph.Nodes.Add(TEXT("Vein"), Graph.Code(CMOT_Float1, { TEXT("Among"), TEXT("Veined"), TEXT("Veins"), TEXT("VeinsApart"), TEXT("VeinsWide") }, SomaLiquidLooksVein));
	}

	/**
	 * A layer of the liquid on a mesh of whoever draws it (ESomaLiquidSurface::Layer): drawn with the mesh's own corners, as an overlay on it, and as deep at each place as a map over the mesh's pattern says.
	 * It puts under the names "Said" and "Faces" what the rest of the graph goes by: how much liquid is behind the point, and which way its skin faces there. Its corners stand as far out as it is deep, and where there is
	 * none of it nothing is drawn. The numbers that whoever draws it sets: "LayerMap", the map, how deep it is in cm as its red; "LayerSize", how many places that has along and across; "LayerPlace": 0 where the
	 * pattern is the first of the mesh's texture coordinates, or else by how much the pattern goes on with a cm along X and along Y of the mesh's own space (its first two), from which place there on (its last two).
	 */
	void SomaLiquidLooksLayer(FSomaLiquidLooksGraph& Graph)
	{
		UMaterial* Material = Graph.Material;
		Material->BlendMode = BLEND_Masked;
		Material->OpacityMaskClipValue = 0.5f;
		Material->bTangentSpaceNormal = false;
		const auto Reads = [](UMaterialExpressionCustom* Node, const TCHAR* As, UMaterialExpression* From, int32 Output = 0)
		{
			FCustomInput& Input = Node->Inputs.AddDefaulted_GetRef();
			Input.InputName = As;
			Input.Input.Connect(Output, From);
		};
		const auto Code = [&Graph](ECustomMaterialOutputType Type, const TCHAR* Text)
		{
			UMaterialExpressionCustom* Made = Graph.Add<UMaterialExpressionCustom>();
			Made->OutputType = Type;
			Made->Inputs.Reset();
			Made->Code = Text;
			Made->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidLayer.ush"));
			return Made;
		};
		const auto Number = [&Graph](const TCHAR* Name, float AsItComes)
		{
			UMaterialExpressionScalarParameter* Given = Graph.Add<UMaterialExpressionScalarParameter>();
			Given->ParameterName = Name;
			Given->DefaultValue = AsItComes;
			Given->Group = TEXT("Drawn");
			return Given;
		};
		const auto Four = [&Graph](const TCHAR* Name, const FLinearColor& AsItComes)
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Name;
			Given->DefaultValue = AsItComes;
			Given->Group = TEXT("Drawn");
			return Given;
		};
		UMaterialExpressionTextureObjectParameter* Map = Graph.Add<UMaterialExpressionTextureObjectParameter>();
		Map->ParameterName = TEXT("LayerMap");
		Map->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
		Map->AutoSetSampleType();
		UMaterialExpressionVectorParameter* Size = Four(TEXT("LayerSize"), FLinearColor(2.f, 2.f, 0.f, 0.f));
		UMaterialExpressionVectorParameter* Place = Four(TEXT("LayerPlace"), FLinearColor(0.f, 0.f, 0.f, 0.f));
		UMaterialExpressionScalarParameter* Edge = Number(TEXT("LayerEdge"), 0.05f);
		UMaterialExpressionScalarParameter* Round = Number(TEXT("LayerRound"), 0.3f);
		UMaterialExpressionScalarParameter* Lifts = Number(TEXT("LayerLifts"), 0.08f);
		UMaterialExpressionVertexNormalWS* Out = Graph.Add<UMaterialExpressionVertexNormalWS>();
		// (where in the pattern a corner is: worked out where the corners are, and carried from there to each point that is drawn)
		UMaterialExpressionCustom* Pattern = Code(CMOT_Float2, TEXT("return LayerPlace.x != 0.0 ? (Mine.xy - LayerPlace.zw) * LayerPlace.xy : Theirs;"));
		Reads(Pattern, TEXT("LayerPlace"), Place, 5);
		Reads(Pattern, TEXT("Mine"), Graph.Add<UMaterialExpressionPreSkinnedPosition>());
		Reads(Pattern, TEXT("Theirs"), Graph.Add<UMaterialExpressionTextureCoordinate>());
		UMaterialExpressionVertexInterpolator* Carried = Graph.Add<UMaterialExpressionVertexInterpolator>();
		Carried->Input.Connect(0, Pattern);
		UMaterialExpressionCustom* Stands = Code(CMOT_Float3, TEXT("return normalize(Out) * (Lifts + SomaLiquidLayerRise(SomaLiquidLayerAt(LayerMap, LayerSize.xy, Pattern).x, Edge, Round).x);"));
		Reads(Stands, TEXT("Out"), Out);
		Reads(Stands, TEXT("Lifts"), Lifts);
		Reads(Stands, TEXT("LayerMap"), Map);
		Reads(Stands, TEXT("LayerSize"), Size, 5);
		Reads(Stands, TEXT("Pattern"), Pattern);
		Reads(Stands, TEXT("Edge"), Edge);
		Reads(Stands, TEXT("Round"), Round);
		UMaterialExpressionCustom* Seen = Code(CMOT_Float3, TEXT("return SomaLiquidLayerAt(LayerMap, LayerSize.xy, Pattern);"));
		Reads(Seen, TEXT("LayerMap"), Map);
		Reads(Seen, TEXT("LayerSize"), Size, 5);
		Reads(Seen, TEXT("Pattern"), Carried);
		// (as deep as it is drawn)
		UMaterialExpressionCustom* Said = Code(CMOT_Float2, TEXT("return float2(max(SomaLiquidLayerRise(Seen.x, Edge, Round).x, 0.02), 1.0);"));
		Reads(Said, TEXT("Seen"), Seen);
		Reads(Said, TEXT("Edge"), Edge);
		Reads(Said, TEXT("Round"), Round);
		Graph.Nodes.Add(TEXT("Said"), Said);
		UMaterialExpressionWorldPosition* Near = Graph.Add<UMaterialExpressionWorldPosition>();
		Near->WorldPositionShaderOffset = WPT_CameraRelative;
		UMaterialExpressionCustom* Faces = Code(CMOT_Float3, TEXT("return SomaLiquidLayerFaces(Seen, Edge, Round, Out, At, Pattern);"));
		Reads(Faces, TEXT("Seen"), Seen);
		Reads(Faces, TEXT("Edge"), Edge);
		Reads(Faces, TEXT("Round"), Round);
		Reads(Faces, TEXT("Out"), Out);
		Reads(Faces, TEXT("At"), Near);
		Reads(Faces, TEXT("Pattern"), Carried);
		Graph.Nodes.Add(TEXT("Faces"), Faces);
		UMaterialExpressionCustom* There = Code(CMOT_Float1, TEXT("return Seen.x > Edge ? 1.0 : 0.0;"));
		Reads(There, TEXT("Seen"), Seen);
		Reads(There, TEXT("Edge"), Edge);
		Material->GetEditorOnlyData()->OpacityMask.Connect(0, There);
		Material->GetEditorOnlyData()->Normal.Connect(0, Faces);
		Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Stands);
	}

	/**
	 * Over the liquid's own colour, what glows in it, its roughness, what it throws back and how much it covers: the frost on what of it is cold (Shaders/Private/SomaLiquidFrost.ush). How cold it is the colour of each point says: white
	 * where nothing is cold, less red the colder it is, less green the further it is set solid. Only where the one who draws has set the number "Chilled" to 1, for a mesh may have colours of its own that say something else.
	 * (What is made of the liquid all over, as a creature is, has its frost as a layer: SomaLiquidLooksRime.)
	 */
	void SomaLiquidLooksFrosted(FSomaLiquidLooksGraph& Graph, UMaterialExpression* Colour, UMaterialExpression* Glows, UMaterialExpression* Rough, UMaterialExpression* Throws, UMaterialExpression* Covers)
	{
		UMaterialExpressionCustom* SetHard = Graph.Code(CMOT_Float1, { TEXT("Green=ToldG"), TEXT("Chilled") }, TEXT("return saturate(1.0 - Green) * Chilled;"));
		Graph.Nodes.Add(TEXT("SetHard"), SetHard);
		UMaterialExpressionCustom* Frost = Graph.Code(CMOT_Float4, { TEXT("At=World"), TEXT("Faces"), TEXT("Looks"), TEXT("Red=ToldR"), TEXT("SetHard"), TEXT("Chilled"), TEXT("Frosts") },
			TEXT("const float3 X = DDX(GetTranslatedWorldPosition(Parameters)), Y = DDY(GetTranslatedWorldPosition(Parameters));\n"
				"const float Cold = saturate(1.0 - Red) * Chilled;\n"
				"float4 Its = float4(0.0, 0.0, 0.0, Cold);\n"
				"BRANCH\n"
				"if (Cold > 0.004)\n"
				"{\n"
				"	const FSomaFrost Is = SomaFrostAt(At, normalize(Faces), normalize(Looks), max(length(X), length(Y)), Cold, SetHard, Frosts);\n"
				"	Its = float4(Is.Covers, Is.White, Is.Rough, Cold);\n"
				"}\n"
				"return Its;"));
		Frost->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidFrost.ush"));
		Graph.Nodes.Add(TEXT("Frost"), Frost);
		Graph.Nodes.Add(TEXT("OwnColour"), Colour);
		Graph.Nodes.Add(TEXT("OwnGlow"), Glows);
		Graph.Nodes.Add(TEXT("OwnRough"), Rough);
		Graph.Nodes.Add(TEXT("OwnThrows"), Throws);
		Graph.Nodes.Add(TEXT("OwnCovers"), Covers);
		Graph.Nodes.Add(TEXT("OwnMetal"), Graph.LooseMetal());
		UMaterialEditorOnlyData* To = Graph.Material->GetEditorOnlyData();
		// (white with a breath of what it is frozen out of, or clear ice as blue as ice is, or in the colour of a liquid on which little frost lies; and one that nobody sees into, like glue, shows its cold in its own colour too: as the ice on
		// a pool does, SomaLiquidLooksIce)
		To->BaseColor.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Frost"), TEXT("OwnColour"), TEXT("OwnCovers"), TEXT("Colour"), TEXT("Shows"), TEXT("Frosts"), TEXT("SetHard") },
			TEXT("float3 Mine = OwnColour * lerp(1.0, float3(0.40, 0.60, 0.86), 0.9 * saturate(Shows) * SetHard * smoothstep(0.75, 1.0, Frost.w));\n"
				"float3 Clear = lerp(float3(0.22, 0.40, 0.50), Colour, max(saturate(Shows), 1.0 - Frosts));\n"
				"float3 White = lerp(float3(0.80, 0.88, 0.94), Colour, 0.10 + 0.18 * saturate(Shows));\n"
				"return lerp(Mine, lerp(Clear, White, Frost.y), Frost.x / max(Frost.x + OwnCovers * (1.0 - Frost.x), 0.001));")));
		To->Opacity.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Frost"), TEXT("OwnCovers") }, TEXT("return saturate(1.0 - (1.0 - Frost.x) * (1.0 - OwnCovers));")));
		To->EmissiveColor.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Frost"), TEXT("OwnGlow") }, TEXT("return OwnGlow * (1.0 - Frost.x);")));
		To->Metallic.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Frost"), TEXT("OwnMetal") }, TEXT("return OwnMetal * (1.0 - Frost.x);")));
		To->Roughness.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Frost"), TEXT("OwnRough") }, TEXT("return lerp(OwnRough, max(OwnRough, Frost.z), saturate(max(2.0 * Frost.x, Frost.w * Frost.w)));")));
		To->Specular.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Frost"), TEXT("OwnThrows") }, TEXT("return lerp(OwnThrows, 0.35, Frost.x);")));
	}

	/**
	 * How far off each corner of a loose liquid's skin was in the frame before: as far back as it goes in one, which its colour says (SomaLiquidGoes.ush, and why it has to). In the frame that is drawn: nothing.
	 */
	UMaterialExpression* SomaLiquidLooksWent(FSomaLiquidLooksGraph& Graph)
	{
		UMaterialExpressionCustom* Was = Graph.Code(CMOT_Float3, { TEXT("Blue=ToldB"), TEXT("Hides=ToldA") }, TEXT("return SomaLiquidGoes(Blue, Hides) * -View.DeltaTime;"));
		Was->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidGoes.ush"));
		UMaterialExpressionPreviousFrameSwitch* Which = Graph.Add<UMaterialExpressionPreviousFrameSwitch>();
		Which->CurrentFrame.Connect(0, Graph.Add<UMaterialExpressionConstant3Vector>());
		Which->PreviousFrame.Connect(0, Was);
		return Which;
	}

	/** The same for a skin that nothing else moves the corners of. */
	void SomaLiquidLooksGoes(FSomaLiquidLooksGraph& Graph)
	{
		Graph.Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, SomaLiquidLooksWent(Graph));
	}

	/**
	 * What somebody inside does to the skin that a creature made of liquid wears on its mesh (SomaLiquidWorn.ush, USomaLiquidMaterials::PushWorn and CutWorn): its corners are moved, in the mesh's own space, and all that goes by the way it
	 * faces goes by how it does then. Comes before anything that reads "Faces".
	 */
	void SomaLiquidLooksWorn(FSomaLiquidLooksGraph& Graph)
	{
		UMaterial* Material = Graph.Material;
		UMaterialExpressionWorldPosition* At = Graph.Add<UMaterialExpressionWorldPosition>();
		At->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		UMaterialExpressionTransformPosition* AtIn = Graph.Add<UMaterialExpressionTransformPosition>();
		AtIn->TransformSourceType = TRANSFORMPOSSOURCE_World;
		AtIn->TransformType = TRANSFORMPOSSOURCE_Local;
		AtIn->Input.Connect(0, At);
		const auto Turns = [&Graph](UMaterialExpression* Of, int32 Output, bool bBack)
		{
			UMaterialExpressionTransform* Is = Graph.Add<UMaterialExpressionTransform>();
			Is->TransformSourceType = bBack ? TRANSFORMSOURCE_Local : TRANSFORMSOURCE_World;
			Is->TransformType = bBack ? TRANSFORM_World : TRANSFORM_Local;
			Is->Input.Connect(Output, Of);
			return Is;
		};
		UMaterialExpressionCustom* Pushed = Graph.Add<UMaterialExpressionCustom>();
		Pushed->OutputType = CMOT_Float3;
		Pushed->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidWorn.ush"));
		Pushed->Inputs.Reset();
		const auto Reads = [Pushed](const FString& As, UMaterialExpression* From, int32 Output)
		{
			FCustomInput& Input = Pushed->Inputs.AddDefaulted_GetRef();
			Input.InputName = FName(*As);
			Input.Input.Connect(Output, From);
		};
		const auto Given = [&Graph, &Reads](const FString& Name, const FLinearColor& AsItComes)
		{
			UMaterialExpressionVectorParameter* Is = Graph.Add<UMaterialExpressionVectorParameter>();
			Is->ParameterName = FName(*Name);
			Is->DefaultValue = AsItComes;
			Is->Group = TEXT("Drawn");
			Reads(Name, Is, 5);
		};
		Reads(TEXT("At"), AtIn, 0);
		Reads(TEXT("Faces"), Turns(Graph.Add<UMaterialExpressionVertexNormalWS>(), 0, false), 0);
		Reads(TEXT("Num"), Graph.Parameter(TEXT("JointsNum")), 0);
		Reads(TEXT("Yields"), Graph.Add<UMaterialExpressionVertexColor>(), 1);
		FString Is, Goes;
		for (int32 k = 0; k < USomaLiquidMaterials::WornJoints; ++k)
		{
			const FString Joint = FString::Printf(TEXT("Joint%d"), k), Its = FString::Printf(TEXT("JointGoes%d"), k);
			Given(Joint, FLinearColor(0.f, 0.f, 0.f, 0.f));
			Given(Its, FLinearColor(0.f, 0.f, 0.f, 0.f));
			Is += (k > 0 ? TEXT(", ") : TEXT("")) + Joint;
			Goes += (k > 0 ? TEXT(", ") : TEXT("")) + Its;
		}
		FCustomOutput& Then = Pushed->AdditionalOutputs.AddDefaulted_GetRef();
		Then.OutputName = TEXT("Then");
		Then.OutputType = CMOT_Float3;
		Pushed->RebuildOutputs();
		// (a shadow is the creature's own, as it is with nobody inside: the few cm more can't be told in it, and each lamp that throws one would work all of this out again for every corner)
		Pushed->Code = FString::Printf(TEXT(
			"float3 By = 0.0;\n"
			"Then = Faces;\n"
			"#if !SHADOW_DEPTH_SHADER\n"
			"[branch] if (Num > 1.5)\n"
			"{\n"
			"	const float4 Is[SOMA_WORN_JOINTS] = { %s };\n"
			"	const float4 Goes[SOMA_WORN_JOINTS] = { %s };\n"
			"	By = SomaWornPushes(At, Then, Is, Goes, int(Num + 0.5), Yields);\n"
			"}\n"
			"#endif\n"
			"return By;"), *Is, *Goes);
		// (the wall is the world's, and stands still)
		UMaterialExpressionVectorParameter* Wall = Graph.Add<UMaterialExpressionVectorParameter>();
		Wall->ParameterName = TEXT("WornCut");
		Wall->DefaultValue = FLinearColor(0.f, 0.f, 0.f, -1000.f);
		Wall->Group = TEXT("Drawn");
		UMaterialExpressionCustom* Cut = Graph.Add<UMaterialExpressionCustom>();
		Cut->OutputType = CMOT_Float3;
		Cut->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidWorn.ush"));
		Cut->Inputs.Reset();
		const TTuple<const TCHAR*, UMaterialExpression*, int32> Has[] = { { TEXT("At"), At, 0 }, { TEXT("By"), Turns(Pushed, 0, true), 0 }, { TEXT("Wall"), Wall, 5 } };
		for (const TTuple<const TCHAR*, UMaterialExpression*, int32>& Each : Has)
		{
			FCustomInput& Input = Cut->Inputs.AddDefaulted_GetRef();
			Input.InputName = Each.Get<0>();
			Input.Input.Connect(Each.Get<2>(), Each.Get<1>());
		}
		Cut->Code = TEXT("return By + SomaWornCut(At + By, Wall);");
		Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Cut);
		UMaterialExpressionVertexInterpolator* Carried = Graph.Add<UMaterialExpressionVertexInterpolator>();
		Carried->Input.Connect(0, Turns(Pushed, 1, true));
		Graph.Nodes.Add(TEXT("Faces"), Carried);
		UMaterialExpression* Even = Graph.Code(CMOT_Float3, { TEXT("Faces") }, TEXT("return normalize(Faces);"));
		Graph.Nodes.Add(TEXT("Faces"), Even);
		Material->bTangentSpaceNormal = false;
		Material->GetEditorOnlyData()->Normal.Connect(0, Even);
	}

	/**
	 * What a solid metal glows with: what it does as any liquid (Glows), and what it throws back in the colour that it has at that point where the engine gives it nothing to: the sky of its own (SomaLiquidGleam.ush), or in a dark hall where the engine has no
	 * mirrors the one that takes their place (SomaLiquidHall.ush). Rough: which number says how rough it is. Lies: what of it lies level has none of that sky, for it would look like paint.
	 */
	UMaterialExpressionCustom* SomaLiquidLooksGleams(FSomaLiquidLooksGraph& Graph, UMaterialExpression* Colour, UMaterialExpression* Glows, const TCHAR* Rough, bool bLies)
	{
		Graph.Nodes.Add(TEXT("GleamsIn"), Colour);
		Graph.Nodes.Add(TEXT("GleamsOver"), Glows);
		UMaterialExpressionCustom* Both = Graph.Code(CMOT_Float3, { TEXT("GleamsIn"), TEXT("GleamsOver"), TEXT("Gleam"), TEXT("Metal"), Rough, TEXT("Middle"), TEXT("Half"), TEXT("World"), TEXT("HallIs"), TEXT("HallOf") },
			FString::Printf(TEXT("return GleamsOver + SomaLiquidGleam(Parameters, GleamsIn, Gleam * Metal * (1.0 - saturate(HallIs.x)), Rough, %s)\n"
				"	+ SomaLiquidHall(Parameters, GleamsIn, Rough, Middle, Half, World, HallIs, HallOf) * Metal;"), bLies ? TEXT("1.0") : TEXT("0.0")));
		Both->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidGleam.ush"));
		Both->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidHall.ush"));
		return Both;
	}

	/** A metal that has such a hall to mirror throws back hardly any of the light that is everywhere besides, as far as it is polished. Called once all else of it is joined: it goes by the colour and the roughness that it has come out with, frost and all. */
	void SomaLiquidLooksHallLeaves(FSomaLiquidLooksGraph& Graph)
	{
		UMaterialEditorOnlyData* To = Graph.Material->GetEditorOnlyData();
		check(To->BaseColor.Expression && To->BaseColor.OutputIndex == 0 && To->Roughness.Expression && To->Roughness.OutputIndex == 0);
		Graph.Nodes.Add(TEXT("ColourAsDrawn"), To->BaseColor.Expression);
		Graph.Nodes.Add(TEXT("RoughAsDrawn"), To->Roughness.Expression);
		const std::initializer_list<const TCHAR*> From = { TEXT("Colour=ColourAsDrawn"), TEXT("Rough=RoughAsDrawn"), TEXT("HallIs") };
		UMaterialExpressionCustom* Pale = Graph.Code(CMOT_Float3, From, TEXT("return SomaLiquidHallLeaves(Colour, Rough, HallIs).xyz;"));
		UMaterialExpressionCustom* Rough = Graph.Code(CMOT_Float1, From, TEXT("return SomaLiquidHallLeaves(Colour, Rough, HallIs).w;"));
		for (UMaterialExpressionCustom* Each : { Pale, Rough })
		{
			Each->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidHall.ush"));
		}
		To->BaseColor.Connect(0, Pale);
		To->Roughness.Connect(0, Rough);
	}

	/**
	 * The liquid itself, where it runs, pours and lies: the engine's water shading (what is behind the skin is drawn
	 * through it, the dimmer and the more of the liquid's colour the more liquid the light has come through), with
	 * a layer of the liquid's own colour on top of it, which every lamp lights. The mesh it is drawn on says with
	 * the first of its texture coordinates how many cm of liquid are behind each point, and with the second whether
	 * something solid is (USomaFluidComponent). Mixed: for several liquids drawn as one, whose looks go over into one
	 * another (USomaFluidComponent::bDrawnAsOne). Layer: a layer of it on somebody else's mesh, by a map (SomaLiquidLooksLayer). Worn: the skin of a creature, on its mesh with bones, which whoever is inside
	 * pushes out (SomaLiquidLooksWorn). Metal: one that nobody sees into, and that is solid therefore: the engine takes the mirror image off its water over the last half metre before whatever is behind that (SingleLayerWaterComposite.usf,
	 * "ShoreOpacity"), so that quicksilver was the duller the thinner it lay.
	 */
	/**
	 * How much of its first look a wide column still has at a place, as a node "Keeps" for FSomaLiquidLooksGraph::Between (USomaLiquidPillarComponent::TakesSecondLook; SomaPillarTurned in SomaLiquidColumn.ush). From here on the graph has two looks.
	 * At, Up, Size: the names under which it reads where the column stands and how large it is; Where: the place. bSkin: of the column's own surface, through which one sees some way into it. Its material is that of thin columns as well: those have no size, and the red of the vertex colour says it.
	 */
	void SomaLiquidLooksKeeps(FSomaLiquidLooksGraph& Graph, const TCHAR* At, const TCHAR* Up, const TCHAR* Size, const TCHAR* Where, bool bSkin)
	{
		Graph.bTwoLooks = true;
		UMaterialExpressionVectorParameter* From = Graph.Add<UMaterialExpressionVectorParameter>();
		From->ParameterName = TEXT("SecondFrom");
		From->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
		From->Group = TEXT("Drawn");
		Graph.Nodes.Add(TEXT("SecondFrom"), From);
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("SecondTo")))->DefaultValue = 0.f;
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("SecondOver")))->DefaultValue = 50.f;
		const FString Place = FString(TEXT("Where=")) + Where, Foot = FString(TEXT("Foot=")) + At, Axis = FString(TEXT("Up=")) + Up, Large = FString(TEXT("Size=")) + Size;
		UMaterialExpressionCustom* const Keeps = bSkin
			? Graph.Code(CMOT_Float1, { *Place, *Foot, *Axis, *Large, TEXT("Looks"), TEXT("From=SecondFrom"), TEXT("To=SecondTo"), TEXT("Over=SecondOver"), TEXT("T"), TEXT("Red=ToldR") },
				TEXT("return Size.x > 0.0 ? 1.0 - 0.5 * (SomaPillarTurned(Where - Foot, Up, Size.x, float4(From, To), Over, T) + SomaPillarTurned(Where - Foot - 35.0 * normalize(Looks), Up, Size.x, float4(From, To), Over, T)) : Red;"))
			: Graph.Code(CMOT_Float1, { *Place, *Foot, *Axis, *Large, TEXT("From=SecondFrom"), TEXT("To=SecondTo"), TEXT("Over=SecondOver"), TEXT("T") }, TEXT("return 1.0 - SomaPillarTurned(Where - Foot, Up, Size.x, float4(From, To), Over, T);"));
		Keeps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidColumn.ush"));
		Graph.Nodes.Add(TEXT("Keeps"), Keeps);
	}

	/**
	 * The surface of a column (USomaLiquidColumnComponent, USomaLiquidPillarComponent, SomaLiquidColumn.ush): short waves in its normals, and foam where it is stirred. Its mesh says in the first texture coordinates how much liquid lies behind a point (cm) and how stirred it is there (0 to 1), and in
	 * the second how far along the path the point is (cm) and at what angle round the axis (radians). Comes before anything that reads "Faces" or "Said".
	 */
	void SomaLiquidLooksColumn(FSomaLiquidLooksGraph& Graph)
	{
		const auto Reads = [&Graph](const TCHAR* Name, UMaterialExpression* Is)
		{
			Graph.Nodes.Add(Name, Is);
		};
		Reads(TEXT("ColumnHas"), Graph.Add<UMaterialExpressionTextureCoordinate>());
		UMaterialExpressionTextureCoordinate* Place = Graph.Add<UMaterialExpressionTextureCoordinate>();
		Place->CoordinateIndex = 1;
		Reads(TEXT("ColumnPlace"), Place);
		Reads(TEXT("ColumnFaces"), Graph.Add<UMaterialExpressionVertexNormalWS>());
		Reads(TEXT("ColumnGoes"), Graph.Add<UMaterialExpressionVertexTangentWS>());
		// (nothing of it lies on anything)
		Reads(TEXT("Said"), Graph.Code(CMOT_Float2, { TEXT("Has=ColumnHas") }, TEXT("return float2(Has.x, 0.0);")));
		// (where a wide one stands, whose shape is known by a few numbers, and how bright its ends are: USomaLiquidPillarComponent. For what comes out of the side of that and is to look as a part of it: the direction from which the column counts its angles, and the light of what
		// is so far out. And a swirl in it, that bends its light)
		for (const TPair<const TCHAR*, FLinearColor>& Each : { TPair<const TCHAR*, FLinearColor>(TEXT("ColumnAt"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("ColumnUp"), FLinearColor(0.f, 0.f, 0.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("ColumnSize"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("LitEnds"), FLinearColor(0.f, 0.f, 0.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("ColumnAhead"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("ColumnOuts"), FLinearColor(80.f, 1.f, 1.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("ColumnSwirl"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("ColumnSwirlAlong"), FLinearColor(0.f, 0.f, 0.f, 0.f)) })
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Each.Key;
			Given->DefaultValue = Each.Value;
			Given->Group = TEXT("Drawn");
			Reads(Each.Key, Given);
		}
		if (Graph.bTwoLooks)
		{
			SomaLiquidLooksKeeps(Graph, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("World"), true);
		}
		const TPair<const TCHAR*, float> Numbers[] = { { TEXT("ColumnRuns"), 90.f }, { TEXT("ColumnRipples"), 1.f }, { TEXT("ColumnFoams"), 1.f }, { TEXT("ColumnWide"), 0.f }, { TEXT("ColumnJoins"), 0.f }, { TEXT("ColumnJoinsRuns"), 0.f }, { TEXT("ColumnDenser"), 1.f }, { TEXT("ColumnSwirlWide"), 18.f }, { TEXT("ColumnSwirlBends"), 0.f } };
		for (const TPair<const TCHAR*, float>& Each : Numbers)
		{
			CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(Each.Key))->DefaultValue = Each.Value;
		}
		const TCHAR* const File = TEXT("/Plugin/SomaLiquid/Private/SomaLiquidColumn.ush");
		// (the waves have a whole number of crests round the axis: where the mesh bulges that has to go by one radius for all of it, or it jumps from one number to the next)
		UMaterialExpressionCustom* Waves = Graph.Code(CMOT_Float3, { TEXT("Has=ColumnHas"), TEXT("Place=ColumnPlace"), TEXT("Runs=ColumnRuns"), TEXT("Wide=ColumnWide"), TEXT("At=World"), TEXT("T") },
			TEXT("return SomaColumnWaves(Place.x - Runs * T, Place.y, Wide > 0.0 ? Wide : max(0.5 * Has.x, 0.5), T, max(length(DDX(At)), length(DDY(At))));"));
		Waves->IncludeFilePaths.Add(File);
		Reads(TEXT("ColumnWaves"), Waves);
		UMaterialExpressionCustom* Foam = Graph.Code(CMOT_Float1, { TEXT("Has=ColumnHas"), TEXT("Place=ColumnPlace"), TEXT("Runs=ColumnRuns"), TEXT("Waves=ColumnWaves"), TEXT("T"), TEXT("Foams=ColumnFoams") },
			TEXT("return SomaColumnFoam(Waves, Place.x - Runs * T, Place.y, T, saturate(Has.y * Foams));"));
		Foam->IncludeFilePaths.Add(File);
		Reads(TEXT("Foam"), Foam);
		// (a thin column has shallower waves: none is higher than a share of its radius)
		UMaterialExpressionCustom* Faces = Graph.Code(CMOT_Float3, { TEXT("Faces=ColumnFaces"), TEXT("Goes=ColumnGoes"), TEXT("Waves=ColumnWaves"), TEXT("Has=ColumnHas"), TEXT("Much=ColumnRipples"), TEXT("At=World"), TEXT("T"),
			TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("ColumnAhead"), TEXT("Joins=ColumnJoins"), TEXT("Runs=ColumnJoinsRuns") },
			TEXT("const float Steep = Much * (0.12 + 0.09 * saturate(Has.y)) * saturate(Has.x / 10.0);\n"
				"return SomaColumnJoins(SomaColumnFaces(Faces, Goes, Waves, Steep), Faces, At, ColumnAt, ColumnUp, ColumnAhead, Runs, ColumnSize.x, Joins, T, max(length(DDX(At)), length(DDY(At))), Steep);"));
		Faces->IncludeFilePaths.Add(File);
		Reads(TEXT("Faces"), Faces);
		Graph.Material->bTangentSpaceNormal = false;
		Graph.Material->GetEditorOnlyData()->Normal.Connect(0, Faces);
	}

	/** Light that a liquid gives off by itself, as code for a node that ends with it: reads Unlit, Said, Faces, Looks, LitIn, LitDeep and Glows. Behind: how far it is to whatever is behind the point (cm), as code. */
	FString SomaLiquidLooksLit(const TCHAR* Behind)
	{
		return FString(TEXT("BRANCH\n"
			"if (dot(LitIn, LitIn) > 0.0)\n"
			"{\n"
			"	const float3 N = normalize(Faces), V = normalize(Looks);\n"
			"	const float C = saturate(abs(dot(N, V)));\n"
			"	const float Deep = min(max(Said.x, 0.0) * C, ")) + Behind + TEXT(");\n"
			"	const float3 R = reflect(-V, N);\n"
			"	const float Vault = smoothstep(0.55, 0.92, R.z), Tall = pow(0.5 + 0.5 * cos(3.0 * atan2(R.y, R.x) + 0.7), 12.0) * (1.0 - smoothstep(0.45, 0.9, abs(R.z)));\n"
			"	const float Throws = 0.35 + 0.65 * pow(1.0 - C, 3.0);\n"
			"	Unlit += Glows * (LitIn * (1.0 - exp(-Deep / max(LitDeep, 0.01))) + lerp(LitIn, max(LitIn.r, max(LitIn.g, LitIn.b)), 0.5) * ((1.1 * Vault + 1.6 * Tall) * Throws));\n"
			"}\n"
			"return Unlit;");
	}

	bool SomaLiquidLooksLoose(ESomaLiquidSurface As)
	{
		const bool bWornMetal = As == ESomaLiquidSurface::WornMetal, bWorn = As == ESomaLiquidSurface::Worn || bWornMetal, bMetal = As == ESomaLiquidSurface::Metal || bWornMetal;
		const bool bMixed = As == ESomaLiquidSurface::Mixed, bLayer = As == ESomaLiquidSurface::Layer, bTwoLooks = As == ESomaLiquidSurface::ColumnTwoLooks, bColumn = As == ESomaLiquidSurface::Column || bTwoLooks;
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(bWornMetal ? TEXT("M_SomaLiquidWornMetal") : bWorn ? TEXT("M_SomaLiquidWorn") : bLayer ? TEXT("M_SomaLiquidLayer") : bMixed ? TEXT("M_SomaLiquidMixed") : bMetal ? TEXT("M_SomaLiquidMetal") : bTwoLooks ? TEXT("M_SomaLiquidColumnTwoLooks") : bColumn ? TEXT("M_SomaLiquidColumn") : TEXT("M_SomaLiquidLoose"));
		Graph.bMixed = bMixed;
		Graph.bTwoLooks = bTwoLooks;
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		Material->SetShadingModel(MSM_SingleLayerWater);
		if (bMetal)
		{
			Graph.Solid();
		}
		if (bLayer)
		{
			SomaLiquidLooksLayer(Graph);
		}
		else if (bWorn)
		{
			SomaLiquidLooksWorn(Graph);
		}
		else
		{
			if (bColumn)
			{
				SomaLiquidLooksColumn(Graph);
			}
			SomaLiquidLooksGoes(Graph);
			// (the particles drawn as they are, with soma.FluidBeads, are balls drawn in instances)
			Graph.UsedWith(TEXT("bUsedWithInstancedStaticMeshes"));
		}
		if (!bMixed && !bLayer)
		{
			// (a creature that is to look as if it were made of the liquid wears it on its own skinned mesh)
			Graph.UsedWith(TEXT("bUsedWithSkeletalMesh"));
		}
		if (bWorn)
		{
			// (and the corners of that mesh may be moved: a skin that gives way over something under it)
			Graph.UsedWith(TEXT("bUsedWithMorphTargets"));
		}
		// How far behind its skin the nearest thing seen through it is. Liquid that lies on something is seen past
		// that thing's outline as well: the edge of a layer on a head, a lump hanging behind an ear. There nothing
		// is behind it for a long way, and it is to look as liquid in the air does (more of its own colour, lit;
		// less of the sky thrown back; less of what is behind taken): drawn as what lies on something, with the
		// far sky seen through it, the edge of a layer of honey was a dark band round the head it lay on.
		// (What is solid shows nothing of what is behind it, and is drawn before anybody could say what that is.)
		UMaterialExpression* BehindIt = nullptr;
		UMaterialExpressionPixelDepth* ToIt = nullptr;
		if (UClass* DepthKind = bMetal ? nullptr : FindFirstObject<UClass>(TEXT("MaterialExpressionSceneDepthWithoutWater"), EFindFirstObjectOptions::NativeFirst))
		{
			BehindIt = NewObject<UMaterialExpression>(Material, DepthKind);
			Material->GetExpressionCollection().AddExpression(BehindIt);
			ToIt = Graph.Add<UMaterialExpressionPixelDepth>();
		}
		const auto SeesBehind = [BehindIt, ToIt](UMaterialExpressionCustom* Node)
		{
			if (BehindIt && ToIt)
			{
				FCustomInput& Behind = Node->Inputs.AddDefaulted_GetRef();
				Behind.InputName = TEXT("BehindIt");
				Behind.Input.Connect(0, BehindIt);
				FCustomInput& To = Node->Inputs.AddDefaulted_GetRef();
				To.InputName = TEXT("ToIt");
				To.Input.Connect(0, ToIt);
			}
			return Node;
		};
		// (On: how much it is to be drawn as what lies on something: all of it where something is seen within a
		// couple of its own depths behind it, none of it where the nearest thing behind is a hand's breadth further)
		const FString On = BehindIt && ToIt
			? TEXT("float On = saturate(Said.y) * (1.0 - saturate((BehindIt - ToIt - 2.0 * max(Said.x, 1.0)) / 6.0));\n")
			: TEXT("float On = saturate(Said.y);\n");
		// (Thin: how much it is only a film on what it lies on. A layer of it that thins out to nothing looks, at the
		// last, as the film does that it leaves behind there: what is drawn of that film lies under the liquid's skin
		// and is not seen through it, and dark oil that was a millimetre thick was paler than the skin beside it that
		// it had run off. From two and a half millimetres on, it has taken as much of the light as its film hides.)
		// (A thin film's skin is drawn up to a millimetre further out than the film is thick, SomaFluidSurfaceFilmLift: it
		// goes by how thick it is. By where it is drawn a film of a millimetre looked like deep oil, and was dark patches with
		// hard edges on the paler film it thins out to.)
		// (A layer by a map is liquid to its edge, however shallow: it leaves no film that it could go over into. Nor does a metal, which nobody
		// sees through however thin it is.)
		const FString Thin = On + (bLayer || bMetal ? TEXT("float Thin = 0.0;\n") : TEXT("float Truly = Said.x - 0.1 * smoothstep(0.0, 0.21, Said.x) * (1.0 - smoothstep(0.21, 0.35, Said.x));\n"
			"float Thin = On * (1.0 - Metal) * (1.0 - smoothstep(0.0, 0.25, Truly));\n"));
		// (How round it is: by how fast its skin turns from one point of the picture to the next. A drop does so by more than one over a cm.)
		const TCHAR* const Rounds = TEXT("const float Turns = (length(DDX(Faces)) + length(DDY(Faces))) / max(length(DDX(At)) + length(DDY(At)), 0.001), Round = saturate(0.8 * Turns - 0.15);\n");
		SomaLiquidLooksVeins(Graph, false);
		// Its own colour, with more of the rim's the more slantwise it is seen, and the sheen of colours on that. A
		// thin body of it in the air shows nearly all of its own colour, lit: a deeper shade of it there, or a thread
		// is paler than the coat it runs out of, which is seen against skin through the liquid twice.
		UMaterialExpressionCustom* Colour = SeesBehind(Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("Said"), TEXT("Colour"), TEXT("RimColour"), TEXT("RimBy"), TEXT("Iridescence"), TEXT("SheenStraight"), TEXT("SheenSlant"), TEXT("SheenPower"), TEXT("SheenInAir"), TEXT("DeepensInAir"),
				TEXT("CoatColour"), TEXT("CoatSheen"), TEXT("Vein"), TEXT("VeinColour"), TEXT("SheenOwn"), TEXT("Metal") },
			Thin + TEXT("float F = 1.0 - saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
				"float3 Rainbow = 0.5 + 0.5 * cos(6.2831853 * (F * 1.7 + float3(0.0, 0.33, 0.67)));\n") + SomaLiquidLooksSheenOwn(TEXT("Colour"), TEXT("RimColour")) + TEXT(
				"float Slight = (1.0 - On) * (1.0 - saturate((Said.x - 0.3) / 1.2));\n"
				"float3 Its = lerp(Colour, RimColour, saturate(F * RimBy));\n"
				"float Sheen = saturate(Iridescence * lerp(SheenStraight, SheenSlant, pow(F, max(SheenPower, 0.01))) * (1.0 - (1.0 - SheenInAir) * Slight));\n"
				"Its = lerp(Its, Rainbow, Sheen);\n"
				"Its = lerp(Its, pow(max(Its, 0.0), 1.5), Slight * DeepensInAir);\n"
				"Its = lerp(Its, VeinColour, Vein);\n"
				"float3 Film = 0.0;\n{\n") + SomaLiquidLooksFilmSheen + TEXT("Film = CoatColour + Rainbow * (Much * CoatSheen * Iridescence);\n}\n"
				"return lerp(Its, Film, Thin);")));
		if (bColumn)
		{
			Graph.Nodes.Add(TEXT("PlainColour"), Colour);
			Colour = Graph.Code(CMOT_Float3, { TEXT("Its=PlainColour"), TEXT("Foam"), TEXT("PoolBrokenColour") }, TEXT("return lerp(Its, PoolBrokenColour, Foam);"));
		}
		// (As far as it is only a film it glows with its sheen as the film does that it goes over into: in a dim room, where
		// that glow is most of what is seen of a film, what was left of a liquid on its own film was dark holes in it.)
		UMaterialExpressionCustom* Glows = SeesBehind(Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("Said"), TEXT("Iridescence"), TEXT("CoatGlow"), TEXT("Glows"), TEXT("Metal") },
			Thin + SomaLiquidLooksFilmSheen + TEXT("return Rainbow * (Much * Thin * CoatGlow * Iridescence * Glows);")));
		// The light of lamps that comes through what is in the air, in the liquid's own colour, veins and all: the engine lights the inside of its water by the sun and by the light from all
		// round only, and a white jet with a lamp behind it was dark grey. (Behind liquid that lies on something is what it lies on, and no lamp shines through that.)
		const auto Lights = [&Graph](std::initializer_list<const TCHAR*> Names)
		{
			for (const TCHAR* const Name : Names)
			{
				UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
				Given->ParameterName = Name;
				Given->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
				Given->Group = TEXT("Drawn");
				Graph.Nodes.Add(Name, Graph.bTwoLooks && FName(Name) == TEXT("LitIn") ? Graph.Between(Given, Name) : Given);
			}
		};
		UMaterialExpressionCustom* Lamps = Glows;
		if (bMetal)
		{
			Lamps = SomaLiquidLooksGleams(Graph, Colour, Glows, TEXT("Rough=Roughness"), !bWorn);
		}
		else
		{
			if (bLayer || bWorn)
			{
				Lamps = SeesBehind(Graph.Code(CMOT_Float3, { TEXT("Said"), TEXT("Faces"), TEXT("Takes"), TEXT("Scatters"), TEXT("ScattersOn"), TEXT("Colour"), TEXT("Vein"), TEXT("VeinColour") },
					On + TEXT("return Sheen + SomaLiquidLamps(Parameters, normalize(Faces), Said.x, Takes, Scatters, ScattersOn, Vein) * lerp(Colour, VeinColour, Vein) * (1.0 - On);")));
			}
			else
			{
				// (and what flies is drops: those show the lamps behind them themselves, as far as one sees through the liquid at all. How sharp a lamp is seen in one: as sharp as a point of the picture lets it be, some four degrees at best. Seen no sharper than ten, close to a candle it filled the whole of any drop that was more than a few points wide, and that was a flat yellow chip.
				// In a drop that is itself no more than a few points wide it is spread out further, by the square: as sharp as a point allows there it is one white point that a picture smoothed over several frames takes for noise, and that a screen can't show as bright as it is)
				// (A wide column has lamps in itself, and its glow stands for their light. Of those round it no more comes through than through so much of it as reaches out of it, 12 cm: clear water with a torch beside it was a white candle.)
				const FString Text = On + Rounds + TEXT("const float3 N = normalize(Faces), V = normalize(Looks);\n"
					"const float3 Through = SomaThroughDrop(N, V, Round), Aside = DDX(Through), Down = DDY(Through);\n"
					"const float Apart = dot(Aside, Aside) + dot(Down, Down);\n"
					"float3 Glints;\n"
					"const float3 Comes = SomaLiquidLamps(Parameters, N, ") + (bColumn ? TEXT("ColumnSize.x > 0.0 ? min(Said.x, 12.0) : Said.x") : TEXT("Said.x")) + TEXT(", Takes, Scatters, ScattersOn, Vein, V, Through, min(0.004 + (0.1 + 0.4 * Apart) * Apart, 1.0), ")
					+ (BehindIt && ToIt ? TEXT("max(BehindIt - ToIt, 0.0)") : TEXT("1.e6")) + (bColumn ? TEXT(", ColumnAt - At, ColumnUp, ColumnSize.xy, Glints);\n") : TEXT(", Glints);\n")) + TEXT(
					"const float Clear = (1.0 - lerp(ShowsThin, ShowsInAir, saturate((Said.x - 0.3) / 1.2))) * (1.0 - Vein) * Round;\n"
					"return Sheen + (Comes * lerp(Colour, VeinColour, Vein) + Glints * exp(-(Takes + Scatters) * Said.x) * Clear) * (1.0 - On);");
				const auto Reads = [&](std::initializer_list<const TCHAR*> These) { return SeesBehind(Graph.Code(CMOT_Float3, These, Text)); };
				Lamps = bColumn ? Reads({ TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("Takes"), TEXT("Scatters"), TEXT("ScattersOn"), TEXT("Colour"), TEXT("Vein"), TEXT("VeinColour"), TEXT("ShowsInAir"), TEXT("ShowsThin"), TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize") })
					: Reads({ TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("Takes"), TEXT("Scatters"), TEXT("ScattersOn"), TEXT("Colour"), TEXT("Vein"), TEXT("VeinColour"), TEXT("ShowsInAir"), TEXT("ShowsThin") });
				Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidRipples.ush"));
			}
			Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidLamps.ush"));
			FCustomInput& Sheen = Lamps->Inputs.AddDefaulted_GetRef();
			Sheen.InputName = TEXT("Sheen");
			Sheen.Input.Connect(0, Glows);
		}
		// Drops that a pool on its side has struck out of itself show the light that it glows with, for a drop is a lens (USomaUprightPoolComponent::bKeepsDrops, which says where it stands; SomaLiquidRipples.ush). The engine draws its water without any other water behind it, so
		// a drop before the pool showed the dark stone behind that, and was a grey pebble.
		if (As == ESomaLiquidSurface::Loose)
		{
			Lights({ TEXT("LitAt"), TEXT("LitOut"), TEXT("LitUp") });
			Graph.Nodes.Add(TEXT("Before"), Lamps);
			Lamps = SeesBehind(Graph.Code(CMOT_Float3, { TEXT("Before"), TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("LitAt"), TEXT("LitOut"), TEXT("LitUp"), TEXT("OpensWide"), TEXT("OpensHigh"), TEXT("PoolGlowColour"), TEXT("PoolGlow"), TEXT("PoolGlowDeep"), TEXT("Glows") },
				FString(Rounds) + TEXT("BRANCH\n"
					"if (OpensWide > 0.0)\n"
					"{\n"
					"	Before += PoolGlowColour * (PoolGlow * Glows * SomaDropShows(At - LitAt, LitOut, LitUp, Faces, Looks, float2(0.5 * OpensWide, OpensHigh), PoolGlowDeep, Round, ") + (BehindIt && ToIt ? TEXT("max(BehindIt - ToIt, 0.0)") : TEXT("1.e6")) + TEXT("));\n"
					"}\n"
					"return Before;")));
			Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidRipples.ush"));
		}
		if (As == ESomaLiquidSurface::Loose || bColumn)
		{
			// Light that the liquid gives off by itself (USomaLiquidColumnComponent::Glow): the more, the more of it lies between the eye and what is behind, so a round body of it is brightest in its middle, and somebody in it stands before it. LitIn: its colour and strength where the
			// liquid is deep; LitDeep: the depth over which it comes to two thirds of that (cm). A lit liquid in a dark room shows its shape by what it mirrors as well, and there the engine has nothing for it to mirror: so it has a pale vault over it and a few tall bright places all round,
			// as bright as its own light makes them.
			Lights({ TEXT("LitIn") });
			Graph.Nodes.Add(TEXT("Unlit"), Lamps);
			const FString Behind = BehindIt && ToIt ? TEXT("max(BehindIt - ToIt, 0.0)") : TEXT("1.e6");
			if (bColumn)
			{
				// (A wide one, whose shape is known by a few numbers, USomaLiquidPillarComponent: what lies before and behind each point of it is reckoned with, and it is brightest at its foot and its top. SomaLiquidColumn.ush.)
				Lamps = SeesBehind(Graph.Code(CMOT_Float3, { TEXT("Unlit"), TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("LitIn"), TEXT("LitDeep"), TEXT("Glows"), TEXT("At=World"), TEXT("T"), TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"), TEXT("Runs=ColumnRuns"), TEXT("Much=ColumnRipples"), TEXT("Outs=ColumnOuts"), TEXT("Joins=ColumnJoins"), TEXT("There=ColumnJoinsRuns"), TEXT("Denser=ColumnDenser"),
					TEXT("Swirl=ColumnSwirl"), TEXT("Along=ColumnSwirlAlong"), TEXT("Wide=ColumnSwirlWide"), TEXT("Bends=ColumnSwirlBends") },
					FString(TEXT("const float Point = max(length(DDX(At)), length(DDY(At)));\n"
						"BRANCH\n"
						"if (dot(LitIn, LitIn) > 0.0 && ColumnSize.x > 0.0)\n"
						"{\n"
						"	const float Own = max(Said.x, 0.0) * saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
						"	Unlit += Glows * SomaPillarShows(At, Faces, Looks, ColumnAt, ColumnUp, ColumnSize, LitEnds, LitIn, LitDeep, Own, ")) + Behind + TEXT(", T, 0.12 * Much, Joins > 0.0 ? There : Runs, Point, float4(Outs, Denser), float4(Swirl, Bends), float4(Along, Wide));\n"
						"	LitIn = 0.0;\n"
						"}\n") + SomaLiquidLooksLit(*Behind)));
				Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidColumn.ush"));
			}
			else
			{
				Lamps = SeesBehind(Graph.Code(CMOT_Float3, { TEXT("Unlit"), TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("LitIn"), TEXT("LitDeep"), TEXT("Glows") }, SomaLiquidLooksLit(*Behind)));
			}
		}
		if (bColumn)
		{
			// (its waves have nothing to throw back in a dark hall, and it was tinted glass there: as far as its look asks for that (Gleam) it has a sky of its own to mirror, as metals have, the more of it the more slantwise it is seen)
			Graph.Nodes.Add(TEXT("PlainLamps"), Lamps);
			Lamps = Graph.Code(CMOT_Float3, { TEXT("Its=PlainLamps"), TEXT("Faces"), TEXT("Looks"), TEXT("Gleam"), TEXT("Roughness"), TEXT("Foam") },
				TEXT("const float F = 0.03 + 0.97 * pow(1.0 - saturate(abs(dot(normalize(Faces), normalize(Looks)))), 3.5);\n"
					"return Its + SomaLiquidGleam(Parameters, F.xxx * (1.0 - Foam), Gleam, max(Roughness, 0.04), 0.0);"));
			Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidGleam.ush"));
		}
		// (How much it throws back of what is round it. A drop or a thread in the air is all rim to look at, and a
		// rim throws back the whole sky: drawn with as much of that as a flat coat has, it is a pale bead and not the
		// liquid it came from.)
		UMaterialExpressionCustom* Throws = SeesBehind(Graph.Code(CMOT_Float1, { TEXT("Said"), TEXT("Shine"), TEXT("ShineInAir"), TEXT("CoatShine"), TEXT("Metal") },
			Thin + TEXT("return lerp(lerp(ShineInAir, Shine, saturate(max(On, (Said.x - 0.6) / 1.2))), CoatShine, Thin);")));
		// (How much of what is seen is its own skin's colour: what lies on something, what is in the air, and what is
		// thin in the air, which shows more of its own: what is seen in something that thin and round is light bent
		// in from all round and led along it. A vein hides half of what the rest would let through.)
		// (What is thin and flat is a pane and no thread: a sheet of water that has been struck up, or a puddle over stones that lie a few cm lower than what holds it up. With a drop's share of its own those were white paper.)
		// (Where that light is seen is at the rim of what is clear, and its middle is clear: on a drop it is as much in all as if it lay all over it evenly, 0.45 + 3.3 / 6. Evenly all over a sheet of water that has been
		// struck up it was a flat grey flake. The cloudier a liquid is, the less it goes by that: glue shows its own all over, and so do a mesh that wears one and a layer.)
		UMaterialExpressionCustom* Covers = SeesBehind(Graph.Code(CMOT_Float1, { TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("Shows"), TEXT("ShowsInAir"), TEXT("ShowsThin"), TEXT("CoatShowsLeft"), TEXT("Vein"), TEXT("Metal") },
			Thin + TEXT("float Air = lerp(ShowsThin, ShowsInAir, saturate((Said.x - 0.3) / 1.2));\n") + (bLayer || bWorn ? FString() : FString(Rounds) + TEXT("Air = lerp(ShowsInAir, Air, saturate(2.5 * Round));\n"
				"const float F = 1.0 - saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
				"Air = saturate(Air * lerp(1.0, 0.45 + 3.3 * F * F, pow(saturate(1.0 - Air), 4.0)));\n")) + TEXT(
				"float Its = lerp(Air, Shows, On);\n") + (bLayer
				// (the numbers are those of a body of it some 8 mm deep: through less of it more is seen of what it lies on, and through more of it less)
				? TEXT("Its = 1.0 - pow(max(1.0 - Its, 0.0001), Said.x / 0.8);\n") : TEXT("")) + TEXT(
				"return saturate(lerp(Its + 0.5 * Vein * (1.0 - Its), CoatShowsLeft, Thin));")));
		if (bColumn)
		{
			Graph.Nodes.Add(TEXT("PlainCovers"), Covers);
			Covers = Graph.Code(CMOT_Float1, { TEXT("Its=PlainCovers"), TEXT("Foam") }, TEXT("return max(Its, 0.85 * Foam);"));
		}
		UMaterialExpressionCustom* Rough = SeesBehind(Graph.Code(CMOT_Float1, { TEXT("Said"), TEXT("Roughness"), TEXT("CoatRoughness"), TEXT("Metal") },
			Thin + TEXT("return lerp(Roughness, clamp(CoatRoughness, 0.02, 1.0), Thin);")));
		if (bLayer || bWorn)
		{
			// (frost on a creature is a layer over the whole of it: SomaLiquidLooksRime)
			Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Lamps);
			Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.LooseMetal());
			Material->GetEditorOnlyData()->Roughness.Connect(0, Rough);
			Material->GetEditorOnlyData()->Specular.Connect(0, Throws);
			Material->GetEditorOnlyData()->Opacity.Connect(0, Covers);
		}
		else
		{
			SomaLiquidLooksFrosted(Graph, Colour, Lamps, Rough, Throws, Covers);
		}
		if (bMetal)
		{
			SomaLiquidLooksHallLeaves(Graph);
			return SomaLiquidLooksSave(Graph);
		}
		UMaterialExpressionSingleLayerWaterMaterialOutput* Water = Graph.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		UMaterialExpression* Absorbs = Graph.Parameter(TEXT("Takes"));
		UMaterialExpression* Scatters = Graph.Parameter(TEXT("Scatters"));
		// How much of the light it takes goes by how much liquid the light has come through. The engine's water takes
		// that to be liquid all the way to whatever is seen behind the skin: right for liquid that lies on something,
		// and it makes a thread of honey in the air as dark as a pool of it a metre deep. So what a cm takes is made
		// less by as much as the liquid behind the point is less than the way to what is seen behind it; seen at a
		// slant there is more of a layer in the light's way, and less of a round thing. Not as much more or less as by the
		// slant itself: light is bent on its way in, the more the more slantwise it comes, and goes on no more than some
		// forty degrees off the way straight in. (So one looks through all but as much of a string at its edge as in its
		// middle, and through no more of a coat at its rim than a third over what it is thick. Taken as going straight on,
		// the rim of a coat of honey was grey, and the string that ran out of it amber.)
		if (BehindIt && ToIt)
		{
			// (Where it thins out to a film it takes what the film does, and that is as deep as CoatTints says, however near
			// behind the liquid's skin the thing it lies on is drawn.)
			UMaterialExpressionCustom* Part = SeesBehind(Graph.Code(CMOT_Float1, { TEXT("Said"), TEXT("Faces"), TEXT("Looks"), TEXT("CoatTints"), TEXT("Metal") },
				Thin + TEXT("float C = saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
					"float In = sqrt(1.0 - (1.0 - C * C) / (1.45 * 1.45));\n"
					"float Through = (Said.x + CoatTints * Thin) * lerp(In, 1.0 / In, saturate(Said.y));\n"
					"return min(Through / max(BehindIt - ToIt, 0.01), lerp(1.0, 50.0, saturate(CoatTints * Thin * 1000.0)));")));
			Graph.Nodes.Add(TEXT("Part"), Part);
			if (bLayer || bWorn)
			{
				UMaterialExpressionMultiply* AbsorbsHere = Graph.Add<UMaterialExpressionMultiply>();
				AbsorbsHere->A.Connect(0, Absorbs);
				AbsorbsHere->B.Connect(0, Part);
				UMaterialExpressionMultiply* ScattersHere = Graph.Add<UMaterialExpressionMultiply>();
				ScattersHere->A.Connect(0, Scatters);
				ScattersHere->B.Connect(0, Part);
				Water->AbsorptionCoefficients.Connect(0, AbsorbsHere);
				Water->ScatteringCoefficients.Connect(0, ScattersHere);
			}
			else
			{
				// What has been struck up out of a pool in the floor is seen before that pool (USomaFluidComponent::SetSeenBefore), and the engine draws its water without any other water behind it: through a sheet of clear water one saw the dry, lit stone on the
				// pool's bottom, and before the dark pool that was a flat grey board. So how much of the way from here to what is seen there goes through the pool's water is worked out, and that takes and scatters light on the way as it does in the pool itself.
				for (const TCHAR* const Name : { TEXT("PoolAt"), TEXT("PoolAlong"), TEXT("PoolAcross") })
				{
					UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
					Given->ParameterName = Name;
					Given->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
					Given->Group = TEXT("Drawn");
					Graph.Nodes.Add(Name, Given);
				}
				Graph.Nodes.Add(TEXT("Under"), SeesBehind(Graph.Code(CMOT_Float1, { TEXT("At=World"), TEXT("Looks"), TEXT("PoolAt"), TEXT("PoolAlong"), TEXT("PoolAcross") },
					TEXT("BRANCH\n"
						"if (dot(PoolAlong, PoolAlong) > 0.0)\n"
						"{\n"
						"	const float3 From = At - PoolAt, Way = -normalize(Looks);\n"
						"	const float Far = max(BehindIt - ToIt, 0.01) / max(abs(dot(Way, View.ViewForward)), 0.2), Over = max(From.z, 0.0);\n"
						"	if (-Way.z * Far > Over)\n"
						"	{\n"
						"		const float To = Over / -Way.z;\n"
						"		const float3 In = From + Way * To;\n"
						"		return max(abs(dot(In, PoolAlong)), abs(dot(In, PoolAcross))) < 1.0 ? 1.0 - To / Far : 0.0;\n"
						"	}\n"
						"}\n"
						"return 0.0;"))));
				Water->AbsorptionCoefficients.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Takes"), TEXT("Part"), TEXT("Under"), TEXT("PoolTakes"), TEXT("PoolSeenInto") },
					TEXT("return Takes * Part + PoolTakes * (2.3026 * Under / max(PoolSeenInto, 0.01));")));
				Water->ScatteringCoefficients.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Scatters"), TEXT("Part"), TEXT("Under"), TEXT("PoolScatters"), TEXT("PoolSeenInto") },
					TEXT("return Scatters * Part + PoolScatters * (2.3026 * Under / max(PoolSeenInto, 0.01));")));
			}
			// The mist between it and whatever is seen through it, which the engine draws its water without (SomaLiquidMist.ush): as much of what is behind as comes through that is seen, and the light that it
			// throws comes on through the liquid as what is behind does. (And through its frost, as far as that lets it: it goes on top of what is there by now, frost and all.)
			// (Before a pool there is mist as far as its surface, and none in it.)
			UMaterialExpressionCustom* Mist = SeesBehind(bLayer || bWorn ? Graph.Code(CMOT_Float4, {}, TEXT("return SomaLiquidMist(Parameters, ToIt, BehindIt);"))
				: Graph.Code(CMOT_Float4, { TEXT("Under") }, TEXT("return SomaLiquidMist(Parameters, ToIt, lerp(BehindIt, ToIt, Under));")));
			Mist->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidMist.ush"));
			Graph.Nodes.Add(TEXT("Mist"), Mist);
			Graph.Nodes.Add(TEXT("Own"), Material->GetEditorOnlyData()->EmissiveColor.Expression);
			Graph.Nodes.Add(TEXT("Covers"), Material->GetEditorOnlyData()->Opacity.Expression);
			Water->ColorScaleBehindWater.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Mist") }, TEXT("return Mist.aaa;")));
			Material->GetEditorOnlyData()->EmissiveColor.Connect(0, SeesBehind(Graph.Code(CMOT_Float3, { TEXT("Own"), TEXT("Mist"), TEXT("Covers"), TEXT("Part"), TEXT("Takes"), TEXT("Scatters") },
				TEXT("return Own + Mist.rgb * (1.0 - Covers) * exp(-(Takes + Scatters) * Part * max(BehindIt - ToIt, 0.0));"))));
		}
		else
		{
			Water->AbsorptionCoefficients.Connect(0, Absorbs);
			Water->ScatteringCoefficients.Connect(0, Scatters);
		}
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * A coat on skin. What the skin throws back comes up through it: "Stops" says how much of each part of the light the
	 * coat takes and scatters on the way, seen straight on, and the coat's own colour hides as much of the skin as its
	 * opacity says. What the coat itself throws back of the light round it ("Shines") is added whole, however little of
	 * the skin it hides. Drawn into the picture the skin is in, not into one of its own that is laid over it at the last.
	 */
	void SomaLiquidLooksCoat(FSomaLiquidLooksGraph& Graph, UMaterialExpressionCustom* Stops, UMaterialExpressionCustom* Shines)
	{
		UMaterial* Material = Graph.Material;
		Material->BlendMode = BLEND_Translucent;
		Material->SetShadingModel(MSM_ThinTranslucent);
		Material->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
		Material->TranslucencyPass = MTP_BeforeDOF;
		// (Light is bent on its way in, as in the liquid itself: at a slant there is no more than a third more of the coat
		// in its way. The engine takes it to go straight on, and takes off what is thrown back on the way in and on the way
		// out: both are given back here, so that a coat that stops nothing leaves the skin under it as it is.)
		UMaterialExpressionCustom* Lets = Graph.Code(CMOT_Float3, { TEXT("Faces"), TEXT("Looks") },
			TEXT("float C = saturate(abs(dot(normalize(Faces), normalize(Looks))) + 0.00001);\n"
				"float In = sqrt(1.0 - (1.0 - C * C) / (1.45 * 1.45));\n"
				"float Straight = 0.08 * saturate(Shines), Edge = pow(1.0 - C, 5.0);\n"
				"float Back = saturate(50.0 * Straight) * Edge + (1.0 - Edge) * Straight;\n"
				"return exp(-C * (Stops / In + 2.0 * log(max(1.0 - Back, 0.05))));"));
		FCustomInput& Stopped = Lets->Inputs.AddDefaulted_GetRef();
		Stopped.InputName = TEXT("Stops");
		Stopped.Input.Connect(0, Stops);
		FCustomInput& Shone = Lets->Inputs.AddDefaulted_GetRef();
		Shone.InputName = TEXT("Shines");
		Shone.Input.Connect(0, Shines);
		UMaterialExpressionThinTranslucentMaterialOutput* Coat = Graph.Add<UMaterialExpressionThinTranslucentMaterialOutput>();
		Coat->TransmittanceColor.Connect(0, Lets);
	}

	/** The feathers of frost as SomaLiquidIce.ush has them (SomaIceHash, SomaIceTwo, SomaIceOne, SomaIceNoise, SomaIceFeathers), number for number, on a square that goes on beyond each of its sides with the other. */
	struct FSomaLiquidLooksFeathers
	{
		/** So many points that they grow out of lie along a side. */
		static constexpr int32 Points = 8;

		static uint32 Hash(int32 X, int32 Y, uint32 Salt)
		{
			uint32 Its = (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u) ^ Salt;
			Its ^= Its >> 13;
			Its *= 0x5bd1e995u;
			return Its ^ (Its >> 15);
		}
		static FVector2f Two(uint32 Its)
		{
			return FVector2f(float(Its & 0xffffu), float(Its >> 16)) / 65535.f;
		}
		static float One(uint32 Its)
		{
			return float((Its * 0x9e3779b1u) >> 16) / 65535.f;
		}
		static int32 Round(int32 Of, int32 Side)
		{
			return ((Of % Side) + Side) % Side;
		}

		/** The noise that they waver by (Side: so many of its own steps lie along a side of the square; P: in those). */
		static float Noise(const FVector2f& P, int32 Side)
		{
			const int32 X = FMath::FloorToInt32(P.X), Y = FMath::FloorToInt32(P.Y);
			const FVector2f On(FMath::SmoothStep(0.f, 1.f, P.X - X), FMath::SmoothStep(0.f, 1.f, P.Y - Y));
			const auto At = [Side](int32 U, int32 V) { return Two(Hash(Round(U, Side), Round(V, Side), 0x1234u)).X; };
			return FMath::Lerp(FMath::Lerp(At(X, Y), At(X + 1, Y), On.X), FMath::Lerp(At(X, Y + 1), At(X + 1, Y + 1), On.X), On.Y);
		}

		/** A: the place, in points. How late frost comes to it, and how high it stands there. */
		static FVector2f At(const FVector2f& A, float Barbs, uint32 Salt, float Blur)
		{
			const int32 InX = FMath::FloorToInt32(A.X), InY = FMath::FloorToInt32(A.Y);
			float Late = 9.f, High = 0.f;
			for (int32 n = 0; n < 9; ++n)
			{
				const int32 X = InX + n % 3 - 1, Y = InY + n / 3 - 1;
				const uint32 Own = Hash(Round(X, Points), Round(Y, Points), Salt);
				const FVector2f Off = A - (FVector2f(float(X), float(Y)) + FVector2f(0.1f) + 0.8f * Two(Own));
				const float Far = Off.Size();
				if (Far >= 1.4f || Far * 0.5f >= Late)
				{
					continue;
				}
				const float Turn = (FMath::Atan2(Off.Y, Off.X) / UE_TWO_PI + One(Own) + 1.f) * 5.f, Arm = FMath::FloorToFloat(Turn);
				const FVector2f Its = Two(Hash(int32(Own & 0xffffu), int32(Arm) % 5, Salt + 9u));
				const float Long = 0.45f + 0.75f * Its.X, Angle = (Turn - Arm - 0.5f) * (UE_TWO_PI / 5.f) + (Its.Y - 0.5f) * 0.5f;
				const float Along = Far * FMath::Cos(Angle), Side = Far * FMath::Sin(Angle), Aside = FMath::Abs(Side);
				const float S = (Along - 0.7f * Aside) / Barbs + (Side > 0.f ? 0.5f : 0.f), Barb = FMath::FloorToFloat(S);
				const float Reach = FMath::Max((0.34f + 0.3f * Two(Hash(int32(Barb) + 100 * int32(Arm), int32(Own & 0xffu), Salt + 3u)).X) * (1.f - Along / (1.25f * Long)), 0.f) * FMath::Clamp(3.f * Along, 0.f, 1.f);
				const float Line = FMath::Min(1.1f * Aside, Along > 0.f && Aside < Reach ? FMath::Abs(S - Barb - 0.5f) * Barbs * 0.82f : 1.f);
				const float Here = Far / Long * 0.62f + 0.5f * FMath::SmoothStep(0.f, 0.42f * Barbs + Blur, Line);
				if (Here < Late)
				{
					Late = Here;
					High = (1.f - FMath::SmoothStep(0.f, 0.4f * Barbs + Blur, Line)) * (1.f - 0.5f * FMath::Clamp(Far / Long, 0.f, 1.f));
				}
			}
			return FVector2f(Late, High);
		}
	};

	/**
	 * A picture of those feathers (T_SomaLiquidFeathers), for the rime on a creature: that can fill the screen, and the feathers reckoned anew at each point of it took the graphics chip four times as long as all the rest of the rime
	 * (2026-12-26). The large ones of SomaFrostFeathers are in red (half of how late frost comes to a place) and green (how high it stands there), the small ones in blue and alpha. It is no finer than it is seen: 2 mm to a point for the large ones.
	 */
	bool SomaLiquidLooksFeathers()
	{
		using F = FSomaLiquidLooksFeathers;
		constexpr int32 Side = 512;
		const TCHAR* const Name = TEXT("T_SomaLiquidFeathers");
		UPackage* const Package = CreatePackage(*(FString(TEXT("/SomaLiquid/Liquid/")) + Name));
		Package->FullyLoad();
		UTexture2D* const Its = NewObject<UTexture2D>(Package, FName(Name), RF_Public | RF_Standalone);
		TArray<FColor> Drawn;
		Drawn.SetNumUninitialized(Side * Side);
		ParallelFor(Side, [&Drawn](int32 Row)
		{
			for (int32 n = 0; n < Side; ++n)
			{
				const FVector2f At = FVector2f((n + 0.5f) / Side, (Row + 0.5f) / Side) * F::Points;
				// (they waver by 5 mm within 5 cm, large and small: SomaFrostFeathers)
				const auto Wavers = [&At](float Size, int32 Steps)
				{
					const FVector2f P = At * (float(Steps) / F::Points);
					return At + FVector2f(F::Noise(P, Steps) - 0.5f, F::Noise(P + FVector2f(37.3f), Steps) - 0.5f) * (2.f * 0.005f / Size);
				};
				const FVector2f Large = F::At(Wavers(0.12f, 19), 0.09f, 0x51u, 0.5f * F::Points / Side), Small = F::At(Wavers(0.045f, 7), 0.16f, 0x77u, 0.5f * F::Points / Side);
				const auto Byte = [](float Of) { return uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Of, 0.f, 1.f))); };
				Drawn[Row * Side + n] = FColor(Byte(0.5f * Large.X), Byte(Large.Y), Byte(0.5f * Small.X), Byte(Small.Y));
			}
		});
		Its->Source.Init(Side, Side, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Drawn.GetData()));
		Its->SRGB = false;
		Its->CompressionSettings = TC_VectorDisplacementmap;
		Its->MipGenSettings = TMGS_SimpleAverage;
		Its->NeverStream = true;
		Its->PostEditChange();
		FAssetRegistryModule::AssetCreated(Its);
		Package->MarkPackageDirty();
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		if (!UPackage::SavePackage(Package, Its, *Filename, SaveArgs))
		{
			UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: could not save '%s'"), *Filename);
			return false;
		}
		UE_LOG(LogSomaLiquid, Display, TEXT("SomaLiquidLooks: saved %s (%d x %d)"), *Filename, Side, Side);
		return true;
	}

	/**
	 * Rime on a creature that is cold all through, as a layer over the whole of its mesh, whatever that wears (Shaders/Private/SomaLiquidRime.ush; laid on with SetOverlayMaterial). "Frozen" says how cold it is (0 to 1):
	 * the feathers creep in with it, and have met at 1. They go by the place and the way it faces that each point of the mesh has at rest, so that they go along with its limbs. Where the mesh wears the plugin's skin for a creature, the rime is
	 * pushed out and cut as that is (SomaLiquidLooksWorn; USomaLiquidMaterials::GoesWithWorn tells it).
	 */
	bool SomaLiquidLooksRime()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidRime"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		Material->BlendMode = BLEND_Translucent;
		Material->SetShadingModel(MSM_DefaultLit);
		Material->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
		Material->TranslucencyPass = MTP_BeforeDOF;
		Graph.UsedWith(TEXT("bUsedWithSkeletalMesh"));
		Graph.UsedWith(TEXT("bUsedWithMorphTargets"));
		SomaLiquidLooksWorn(Graph);
		UMaterialExpressionTextureObject* Feathers = Graph.Add<UMaterialExpressionTextureObject>();
		Feathers->Texture = LoadObject<UTexture>(nullptr, TEXT("/SomaLiquid/Liquid/T_SomaLiquidFeathers.T_SomaLiquidFeathers"));
		if (!Feathers->Texture)
		{
			UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: the rime needs the picture T_SomaLiquidFeathers (-Only=Feathers makes it)"));
			return false;
		}
		Feathers->AutoSetSampleType();
		Graph.Nodes.Add(TEXT("Feathers"), Feathers);
		const auto Carries = [&Graph](const TCHAR* Name, UMaterialExpression* From)
		{
			UMaterialExpressionVertexInterpolator* Carried = Graph.Add<UMaterialExpressionVertexInterpolator>();
			Carried->Input.Connect(0, From);
			Graph.Nodes.Add(Name, Carried);
		};
		Carries(TEXT("AtRest"), Graph.Add<UMaterialExpressionPreSkinnedPosition>());
		Carries(TEXT("FacedAtRest"), Graph.Add<UMaterialExpressionPreSkinnedNormal>());
		// (a mesh that is drawn larger than it was made has feathers of the same size as any other)
		UMaterialExpressionCustom* Rime = Graph.Code(CMOT_Float4, { TEXT("At=AtRest"), TEXT("Faced=FacedAtRest"), TEXT("Frozen"), TEXT("Feathers") },
			TEXT("const float3 X = DDX(GetTranslatedWorldPosition(Parameters)), Y = DDY(GetTranslatedWorldPosition(Parameters));\n"
				"const float3 Large = float3(length(TransformLocalVectorToWorld(Parameters, float3(1.0, 0.0, 0.0))), length(TransformLocalVectorToWorld(Parameters, float3(0.0, 1.0, 0.0))),\n"
				"	length(TransformLocalVectorToWorld(Parameters, float3(0.0, 0.0, 1.0))));\n"
				"float4 Its = 0.0;\n"
				"BRANCH\n"
				"if (Frozen > 0.004)\n"
				"{\n"
				"	const FSomaRime Is = SomaRimeAt(Feathers, FeathersSampler, At * Large, normalize(Faced), max(length(X), length(Y)), saturate(Frozen));\n"
				"	Its = float4(Is.Covers, Is.White, Is.Rough, Is.High);\n"
				"}\n"
				"return Its;"));
		Rime->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidRime.ush"));
		Graph.Nodes.Add(TEXT("Rime"), Rime);
		UMaterialEditorOnlyData* To = Material->GetEditorOnlyData();
		To->BaseColor.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Rime") }, TEXT("return lerp(float3(0.26, 0.42, 0.52), float3(0.82, 0.89, 0.94), Rime.y);")));
		To->Roughness.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Rime") }, TEXT("return Rime.z;")));
		To->Specular.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Rime") }, TEXT("return lerp(0.5, 0.25, Rime.y);")));
		To->Opacity.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Rime") }, TEXT("return Rime.x;")));
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * What a liquid leaves on skin (SomaLiquidLooksCoat). How wet the skin is, it is told: for a film drawn over a body's skin,
	 * by the red of each point's colour; for a coat over a whole mesh (bOver), by the number "Wet", or, where the
	 * one who draws has laid a block of numbers through the mesh as it stands at rest ("WetByPlace" at 1), by
	 * what the block has at each point: "WetIn" is the block, a volume texture, and "WetFrom" and "WetSize" say
	 * where it lies in the mesh's own space (SomaWetCoat).
	 */
	bool SomaLiquidLooksFilm(bool bOver)
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(bOver ? TEXT("M_SomaLiquidFilmOver") : TEXT("M_SomaLiquidFilm"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		if (bOver)
		{
			Graph.UsedWith(TEXT("bUsedWithSkeletalMesh"));
			Graph.UsedWith(TEXT("bUsedWithMorphTargets"));
		}
		const TCHAR* Wet = bOver ? TEXT("Wet=WetHere") : TEXT("Wet=ToldR");
		if (bOver)
		{
			// (where each point of the mesh is as it stands at rest: known where its corners are worked out, and
			// carried from there to each point that is drawn)
			UMaterialExpressionPreSkinnedPosition* AtRest = Graph.Add<UMaterialExpressionPreSkinnedPosition>();
			UMaterialExpressionVertexInterpolator* Carried = Graph.Add<UMaterialExpressionVertexInterpolator>();
			Carried->Input.Connect(0, AtRest);
			const auto Place = [&Graph](const TCHAR* Name, const FLinearColor& AsItComes)
			{
				UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
				Given->ParameterName = Name;
				Given->DefaultValue = AsItComes;
				Given->Group = TEXT("Drawn");
				return Given;
			};
			const auto Reads = [](UMaterialExpressionCustom* Node, const TCHAR* As, UMaterialExpression* From, int32 Output)
			{
				FCustomInput& Input = Node->Inputs.AddDefaulted_GetRef();
				Input.InputName = As;
				Input.Input.Connect(Output, From);
			};
			UMaterialExpressionCustom* Where = Graph.Add<UMaterialExpressionCustom>();
			Where->OutputType = CMOT_Float3;
			Where->Inputs.Reset();
			Reads(Where, TEXT("Rest"), Carried, 0);
			Reads(Where, TEXT("WetFrom"), Place(TEXT("WetFrom"), FLinearColor(0.f, 0.f, 0.f, 0.f)), 0);
			Reads(Where, TEXT("WetSize"), Place(TEXT("WetSize"), FLinearColor(100.f, 100.f, 100.f, 0.f)), 0);
			Where->Code = TEXT("return saturate((Rest - WetFrom) / max(WetSize, 0.001));");
			UMaterialExpressionTextureSampleParameterVolume* In = Graph.Add<UMaterialExpressionTextureSampleParameterVolume>();
			In->ParameterName = TEXT("WetIn");
			In->Group = TEXT("Drawn");
			In->Coordinates.Connect(0, Where);
			In->AutoSetSampleType();
			int32 Index = 0;
			UMaterialExpressionCustom* Here = Graph.Add<UMaterialExpressionCustom>();
			Here->OutputType = CMOT_Float1;
			Here->Inputs.Reset();
			Reads(Here, TEXT("Whole"), Graph.Source(TEXT("Wet"), Index), 0);
			Reads(Here, TEXT("Placed"), In, 1);
			Reads(Here, TEXT("ByPlace"), Graph.Source(TEXT("WetByPlace"), Index), 0);
			Here->Code = TEXT("return lerp(Whole, Placed, saturate(ByPlace));");
			Graph.Nodes.Add(TEXT("WetHere"), Here);
		}
		// (The sheen carries over: the coat has the liquid's colours, more of them the more slantwise the skin is seen.)
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("CoatColour"), TEXT("CoatSheen"), TEXT("Iridescence") },
			FString(SomaLiquidLooksFilmSheen) + TEXT("return CoatColour + Rainbow * (Much * CoatSheen * Iridescence);"));
		// (and glows a little with them, so that they are seen in a dim room as well. What it glows with is shown as far as it
		// hides the skin, like its colour: it glows the more the less it hides)
		UMaterialExpressionCustom* Glows = Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("CoatGlow"), TEXT("Iridescence"), TEXT("Glows"), TEXT("CoatShows") },
			FString(SomaLiquidLooksFilmSheen) + TEXT("return Rainbow * (Much * CoatGlow * Iridescence * Glows / max(saturate(CoatShows), 0.002));"));
		// (the drier, the duller and the less it throws back: dry skin has no coat)
		UMaterialExpressionCustom* Roughness = Graph.Code(CMOT_Float1, { Wet, TEXT("CoatRoughness") },
			TEXT("return lerp(0.7, clamp(CoatRoughness, 0.02, 1.0), saturate(Wet * 1.5));"));
		UMaterialExpressionCustom* Shines = Graph.Code(CMOT_Float1, { Wet, TEXT("CoatShine") }, TEXT("return saturate(Wet) * saturate(CoatShine);"));
		UMaterialExpressionCustom* Hides = Graph.Code(CMOT_Float1, { Wet, TEXT("CoatShows") }, TEXT("return saturate(Wet) * max(saturate(CoatShows), 0.002);"));
		UMaterialExpressionCustom* Stops = Graph.Code(CMOT_Float3, { Wet, TEXT("Takes"), TEXT("Scatters"), TEXT("CoatTints") }, TEXT("return max(Takes + Scatters, 0.0) * (saturate(Wet) * max(CoatTints, 0.0));"));
		SomaLiquidLooksCoat(Graph, Stops, Shines);
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.Parameter(TEXT("Metal")));
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Glows);
		Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Hides);
		return SomaLiquidLooksSave(Graph);
	}

	/** The map of the films of up to four liquids on a mesh, and how each of the four looks (SomaLiquidLooksFilmMap says which numbers those are), for a material's nodes. */
	struct FSomaLiquidLooksMap
	{
		UMaterialExpressionTextureSampleParameter2D* Map = nullptr;
		UMaterialExpression* Looks[12] = {};

		/** A node of code reads all of it: "Map", and of each of the four, by its number, "C0" its colour, "K0" its coat and "D0" its tint. */
		void ReadBy(UMaterialExpressionCustom* Node) const
		{
			const auto Reads = [Node](const TCHAR* As, UMaterialExpression* From)
			{
				// (all four of its numbers: the sixth of its outputs)
				FCustomInput& Input = Node->Inputs.AddDefaulted_GetRef();
				Input.InputName = As;
				Input.Input.Connect(5, From);
			};
			Reads(TEXT("Map"), Map);
			static const TCHAR* const Names[12] = { TEXT("C0"), TEXT("K0"), TEXT("D0"), TEXT("C1"), TEXT("K1"), TEXT("D1"), TEXT("C2"), TEXT("K2"), TEXT("D2"), TEXT("C3"), TEXT("K3"), TEXT("D3") };
			for (int32 k = 0; k < 12; ++k)
			{
				Reads(Names[k], Looks[k]);
			}
		}
	};

	FSomaLiquidLooksMap SomaLiquidLooksMapped(FSomaLiquidLooksGraph& Graph)
	{
		FSomaLiquidLooksMap Is;
		Is.Map = Graph.Add<UMaterialExpressionTextureSampleParameter2D>();
		Is.Map->ParameterName = TEXT("WetMap");
		Is.Map->Group = TEXT("Drawn");
		// (Where a place of the texture is in the map: there as well, or on the page that this material of the mesh has for a texture that lies this way round. FSomaWetMapGpu::PlaceOn. The first texture coordinates of the mesh, whatever else a material has under the name "Said".)
		UMaterialExpression** const Said = Graph.Nodes.Find(TEXT("Said"));
		UMaterialExpression* const Told = Said ? *Said : nullptr;
		Graph.Nodes.Remove(TEXT("Said"));
		UMaterialExpressionCustom* Place = Graph.Code(CMOT_Float2, { TEXT("UV=Said") }, TEXT(
			"float4 Page = Parameters.UnMirrored < 0.0 ? WetPageMirrored : WetPage;\n"
			"float2 Half = 0.5 * WetTexel.xy;\n"
			"return all(Page.zw > 0.999) ? UV : Page.xy + clamp(frac(UV) * Page.zw, Half, Page.zw - Half);"));
		if (Told)
		{
			Graph.Nodes.Add(TEXT("Said"), Told);
		}
		for (const TCHAR* const Name : { TEXT("WetPage"), TEXT("WetPageMirrored"), TEXT("WetTexel") })
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Name;
			Given->DefaultValue = FLinearColor(0.f, 0.f, 1.f, 1.f);
			Given->Group = TEXT("Drawn");
			FCustomInput& Input = Place->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
			Input.Input.Connect(5, Given);
		}
		Is.Map->Coordinates.Connect(0, Place);
		Is.Map->AutoSetSampleType();
		for (int32 k = 0; k < 12; ++k)
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = FName(*FString::Printf(TEXT("Film%d%s"), k / 3, k % 3 == 0 ? TEXT("Colour") : k % 3 == 1 ? TEXT("Coat") : TEXT("Tint")));
			Given->DefaultValue = FLinearColor(0.f, 0.f, 0.f, 0.f);
			Given->Group = TEXT("Drawn");
			Is.Looks[k] = Given;
		}
		return Is;
	}

	/**
	 * What up to four liquids leave on a mesh, by a map over its texture space (FSomaWetMap): "WetMap" says how much
	 * of each there is at each point (its red, green, blue and alpha); "Film0Colour" to "Film3Colour" are their
	 * colours, with how much of it shows as the alpha; "Film0Coat" to "Film3Coat", how rough each is, how much it
	 * throws back, how much of a sheen it has and how much of that glows; "Film0Tint" to "Film3Tint", what each stops of
	 * the light that comes up through it from the skin, with how much of a metal it is as the alpha. The coat is M_SomaLiquidFilmOver's. What the
	 * map says runs evenly from wet to dry over several of its texels: the edge of the film is drawn along the line
	 * where it is about half way, so that it is as sharp and as round close up as it is from afar.
	 */
	bool SomaLiquidLooksFilmMap()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidFilmMap"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		Graph.UsedWith(TEXT("bUsedWithSkeletalMesh"));
		Graph.UsedWith(TEXT("bUsedWithMorphTargets"));
		const FSomaLiquidLooksMap Films = SomaLiquidLooksMapped(Graph);
		const auto Node = [&Graph, &Films](ECustomMaterialOutputType Type, bool bSheen, const TCHAR* Text)
		{
			UMaterialExpressionCustom* Made = bSheen ? Graph.Code(Type, { TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T") }, FString()) : Graph.Code(Type, {}, FString());
			Films.ReadBy(Made);
			Made->Code = FString(TEXT(
				"float4 W = saturate(Map);\n"
				"float All = dot(W, 1.0);\n"
				"float Wet = smoothstep(0.2, 0.75, All);\n"
				"W *= Wet / max(All, 0.0001);\n"
				"float4 S = W * float4(C0.a, C1.a, C2.a, C3.a);\n"
				"float Hides = saturate(max(dot(S, 1.0), 0.002 * Wet));\n")) + (bSheen ? SomaLiquidLooksFilmSheen : TEXT("")) + Text;
			return Made;
		};
		UMaterialExpressionCustom* Colour = Node(CMOT_Float3, true,
			TEXT("return (C0.rgb * S.x + C1.rgb * S.y + C2.rgb * S.z + C3.rgb * S.w + Rainbow * (Much * dot(S, float4(K0.b, K1.b, K2.b, K3.b)))) / max(Hides, 0.0001);"));
		UMaterialExpressionCustom* Glows = Node(CMOT_Float3, true, TEXT("return Rainbow * (Much * dot(W, float4(K0.a, K1.a, K2.a, K3.a)) / max(Hides, 0.0001));"));
		UMaterialExpressionCustom* Roughness = Node(CMOT_Float1, false,
			TEXT("return lerp(0.7, dot(W, float4(K0.r, K1.r, K2.r, K3.r)) / max(Wet, 0.0001), saturate(Wet * 1.5));"));
		UMaterialExpressionCustom* Shines = Node(CMOT_Float1, false, TEXT("return saturate(dot(W, float4(K0.g, K1.g, K2.g, K3.g)));"));
		UMaterialExpressionCustom* Hides = Node(CMOT_Float1, false, TEXT("return Hides;"));
		UMaterialExpressionCustom* Stops = Node(CMOT_Float3, false, TEXT("return D0.rgb * W.x + D1.rgb * W.y + D2.rgb * W.z + D3.rgb * W.w;"));
		UMaterialExpressionCustom* Metal = Node(CMOT_Float1, false, TEXT("return saturate(dot(S, float4(D0.a, D1.a, D2.a, D3.a)) / max(Hides, 0.0001));"));
		SomaLiquidLooksCoat(Graph, Stops, Shines);
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Metal);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Glows);
		Material->GetEditorOnlyData()->Roughness.Connect(0, Roughness);
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Hides);
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * The films of up to four liquids on a skinned mesh, as M_SomaLiquidFilmMap draws them, and on top of them the thick coat that a viscous liquid leaves (ESomaLiquidSurface::Thick, FSomaLiquidLook::CoatThick): an overlay on the mesh whose vertices stand out by as much as the coat
	 * is thick. A mesh's material has room for one overlay, so films and coat are drawn by this one. "ThickMap" is the volume texture that says how thick the coat is over the mesh's reference pose, "ThickFrom" where that volume begins (xyz) and how wide a voxel is (w), "ThickSize" how large
	 * it is (all in cm); "Thick0Colour" to "Thick3Colour" are the colours of a thick coat of each of the four, with how much of them shows as the alpha; "Thick0Coat" to "Thick3Coat", how rough it is, how much it throws back, how much of the rim's colour it has at a slant, and whether that
	 * liquid leaves a thick coat at all. "ThickCreases" is the table of the mesh's creases (FSomaThickCoatLay::Creases), "ThickCreaseSlots" how many slots it has (0: the mesh has none), and "ThickTurns" how each of the bones that move the mesh has turned since the reference pose. With
	 * "ThickSides" at 1 it is drawn on the back of the mesh as well, for one whose own material has two sides, and by "ThickNears" nearer to the eye (cm). The rest of the numbers are those of M_SomaLiquidFilmMap, and what light does inside the coat goes by the look that is set with USomaLiquidMaterials::ApplyLook.
	 * (SomaLiquidThick.ush.)
	 */
	bool SomaLiquidLooksThick()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidThick"));
		UMaterial* Material = Graph.Material;
		// (A mesh that is seen from outside only has no back that is drawn all the same: "ThickSides" is 0 then, and the mask leaves it out.)
		Material->TwoSided = true;
		Material->SetShadingModel(MSM_SingleLayerWater);
		Material->BlendMode = BLEND_Masked;
		Material->OpacityMaskClipValue = 0.5f;
		Material->bTangentSpaceNormal = false;
		Graph.UsedWith(TEXT("bUsedWithSkeletalMesh"));
		Graph.UsedWith(TEXT("bUsedWithMorphTargets"));
		const auto Four = [&Graph](const TCHAR* Name, const FLinearColor& AsItComes = FLinearColor(0.f, 0.f, 0.f, 0.f))
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Name;
			Given->DefaultValue = AsItComes;
			Given->Group = TEXT("Drawn");
			return Given;
		};
		// (All four numbers of a vector parameter are the sixth of its outputs.)
		const auto Reads = [](UMaterialExpressionCustom* Node, const TCHAR* As, UMaterialExpression* From, int32 Output = 0)
		{
			FCustomInput& Input = Node->Inputs.AddDefaulted_GetRef();
			Input.InputName = As;
			Input.Input.Connect(Output, From);
		};
		const auto Code = [&Graph](ECustomMaterialOutputType Type, std::initializer_list<const TCHAR*> Names, const FString& Text)
		{
			UMaterialExpressionCustom* Made = Graph.Code(Type, Names, Text);
			Made->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidThick.ush"));
			return Made;
		};

		// How thick the coat is: read at each vertex, to move it out, and at each pixel, with how that changes round it. Where a vertex is in the reference pose is known in the vertex shader only, and goes on to the pixels from there.
		UMaterialExpressionTextureObjectParameter* Volume = Graph.Add<UMaterialExpressionTextureObjectParameter>();
		Volume->ParameterName = TEXT("ThickMap");
		Volume->Group = TEXT("Drawn");
		Volume->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/DefaultVolumeTexture.DefaultVolumeTexture"));
		Volume->AutoSetSampleType();
		UMaterialExpressionVectorParameter* From = Four(TEXT("ThickFrom"), FLinearColor(0.f, 0.f, 0.f, 1.f));
		UMaterialExpressionVectorParameter* Size = Four(TEXT("ThickSize"), FLinearColor(1.f, 1.f, 1.f, 0.f));
		const auto Number = [&Graph](const TCHAR* Name, float AsItComes)
		{
			CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(Name))->DefaultValue = AsItComes;
		};
		Number(TEXT("ThickEdge"), 0.05f);
		Number(TEXT("ThickRound"), 0.35f);
		Number(TEXT("ThickLifts"), 0.04f);
		UMaterialExpressionPreSkinnedPosition* Rest = Graph.Add<UMaterialExpressionPreSkinnedPosition>();
		UMaterialExpressionVertexNormalWS* Out = Graph.Add<UMaterialExpressionVertexNormalWS>();
		// Which way each vertex goes: the way that it faces, and at a crease of the mesh the way that all vertices in its place have in common, so that the coat doesn't part there. "ThickCreases" is the table that has these, "ThickCreaseSlots" how many slots it has (0: the mesh has no crease),
		// and "ThickTurns" says how each bone has turned (FSomaThickCoatLay, SomaThickCreased).
		const auto Table = [&Graph](const TCHAR* Name)
		{
			UMaterialExpressionTextureObjectParameter* Given = Graph.Add<UMaterialExpressionTextureObjectParameter>();
			Given->ParameterName = Name;
			Given->Group = TEXT("Drawn");
			Given->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
			Given->AutoSetSampleType();
			return Given;
		};
		UMaterialExpressionCustom* Creased = Code(CMOT_Float4, { TEXT("ThickCreaseSlots") }, TEXT("return SomaThickCreased(Creases, Turns, ThickCreaseSlots, Rest, RestFaces, UV, Alike);"));
		Reads(Creased, TEXT("Creases"), Table(TEXT("ThickCreases")));
		Reads(Creased, TEXT("Turns"), Table(TEXT("ThickTurns")));
		Reads(Creased, TEXT("Rest"), Rest);
		Reads(Creased, TEXT("RestFaces"), Graph.Add<UMaterialExpressionPreSkinnedNormal>());
		Reads(Creased, TEXT("UV"), Graph.Add<UMaterialExpressionTextureCoordinate>());
		FCustomOutput& Alike = Creased->AdditionalOutputs.AddDefaulted_GetRef();
		Alike.OutputName = TEXT("Alike");
		Alike.OutputType = CMOT_Float1;
		Creased->RebuildOutputs();
		UMaterialExpressionComponentMask* Common = Graph.Add<UMaterialExpressionComponentMask>();
		Common->Input.Connect(0, Creased);
		Common->R = Common->G = Common->B = true;
		UMaterialExpressionTransform* InWorld = Graph.Add<UMaterialExpressionTransform>();
		InWorld->Input.Connect(0, Common);
		InWorld->TransformSourceType = TRANSFORMSOURCE_Local;
		InWorld->TransformType = TRANSFORM_World;
		UMaterialExpressionCustom* Goes = Code(CMOT_Float4, {}, TEXT("return SomaThickGoes(Out, Parameters.TangentToWorld, Creased, Alike, InWorld);"));
		Reads(Goes, TEXT("Out"), Out);
		Reads(Goes, TEXT("InWorld"), InWorld);
		Reads(Goes, TEXT("Creased"), Creased);
		Reads(Goes, TEXT("Alike"), Creased, 1);
		// "ThickSides": whether the mesh is seen from both of its sides (0 or 1; FSomaWetMap says it). The coat is drawn on both sides then, and by "ThickNears" nearer to the eye (cm): by a drop of the
		// loose liquid that may lie on it. (With 0.3 what lay there one drop deep stood out of a thin coat, and of two such waters only the nearer one is drawn, with the bare cloth behind it.) On a mesh
		// that is seen from outside only, a coat is nearer by as much of that as it lacks of its thickness there.
		Number(TEXT("ThickSides"), 0.f);
		Number(TEXT("ThickNears"), 0.8f);
		UMaterialExpressionCustom* Stands = Code(CMOT_Float3, { TEXT("ThickEdge"), TEXT("ThickRound"), TEXT("ThickLifts"), TEXT("ThickSides"), TEXT("ThickNears") },
			TEXT("const float2 Is = SomaThickAt(Volume, VolumeSampler, Rest, From, Size);\n"
				"const float3 ToEye = -GetCameraVectorFromTranslatedWorldPosition(ResolvedView, GetTranslatedWorldPosition(Parameters));\n"
				"Moved = SomaThickNearerForDrops(Is.y, ThickSides, ThickNears, ToEye, ResolvedView.ViewForward);\n"
				"return SomaThickStands(Goes, normalize(Out), ThickLifts + SomaThickRise(Is.x, Is.y, ThickEdge, ThickRound).x, ToEye, ThickSides, ThickNears) + ToEye * SomaThickNearer(Is.y, ThickSides, ThickNears);"));
		Reads(Stands, TEXT("Volume"), Volume);
		Reads(Stands, TEXT("Rest"), Rest);
		Reads(Stands, TEXT("From"), From, 5);
		Reads(Stands, TEXT("Size"), Size);
		Reads(Stands, TEXT("Goes"), Goes);
		Reads(Stands, TEXT("Out"), Out);
		// (By how much it is nearer for the sake of loose drops alone. The mask leaves the coat out where it would be before something else because of that.)
		FCustomOutput& Moved = Stands->AdditionalOutputs.AddDefaulted_GetRef();
		Moved.OutputName = TEXT("Moved");
		Moved.OutputType = CMOT_Float1;
		Stands->RebuildOutputs();
		UMaterialExpressionVertexInterpolator* CarriedMoved = Graph.Add<UMaterialExpressionVertexInterpolator>();
		CarriedMoved->Input.Connect(1, Stands);
		UMaterialExpressionVertexInterpolator* Carried = Graph.Add<UMaterialExpressionVertexInterpolator>();
		Carried->Input.Connect(0, Rest);
		// (By how much that way is another than the one that the vertex faces: a pixel of the coat faces aside by that, too, so that its skin is smooth over the crease.)
		UMaterialExpressionCustom* Aside = Code(CMOT_Float4, {}, TEXT("return SomaThickAside(Goes, normalize(Out));"));
		Reads(Aside, TEXT("Goes"), Goes);
		Reads(Aside, TEXT("Out"), Out);
		UMaterialExpressionVertexInterpolator* CarriedAside = Graph.Add<UMaterialExpressionVertexInterpolator>();
		CarriedAside->Input.Connect(0, Aside);
		UMaterialExpressionCustom* Seen = Code(CMOT_Float4, { TEXT("ThickEdge"), TEXT("ThickRound") }, TEXT("return SomaThickSeen(Volume, VolumeSampler, Rest, From, Size, ThickEdge, ThickRound);"));
		Reads(Seen, TEXT("Volume"), Volume);
		Reads(Seen, TEXT("Rest"), Carried);
		Reads(Seen, TEXT("From"), From, 5);
		Reads(Seen, TEXT("Size"), Size);
		Graph.Nodes.Add(TEXT("Seen"), Seen);
		UMaterialExpressionWorldPosition* Near = Graph.Add<UMaterialExpressionWorldPosition>();
		Near->WorldPositionShaderOffset = WPT_CameraRelative;
		// (On a back the engine turns the normal of its water round by itself. What stands out there does so the other way, so its slopes are given turned round, and so is what a rim faces aside.)
		UMaterialExpressionCustom* Faces = Code(CMOT_Float3, { TEXT("Seen") }, TEXT("return SomaThickFaces(float4(Seen.xyz * Parameters.TwoSidedSign, Seen.w), Out + Aside.xyz * (lerp(1.0, Parameters.TwoSidedSign, Aside.w) * smoothstep(0.0, 0.4, Seen.w)), At, Rest);"));
		Reads(Faces, TEXT("Out"), Out);
		Reads(Faces, TEXT("Aside"), CarriedAside);
		Reads(Faces, TEXT("At"), Near);
		Reads(Faces, TEXT("Rest"), Carried);
		Graph.Nodes.Add(TEXT("Faces"), Faces);

		// The films under it, and how all of it looks: one node, with an output for each thing that the material asks for.
		const FSomaLiquidLooksMap Films = SomaLiquidLooksMapped(Graph);
		UMaterialExpressionCustom* Looks = Code(CMOT_Float3, { TEXT("Seen"), TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("RimColour"), TEXT("Takes") }, FString(SomaLiquidLooksFilmSheen) + TEXT(
			"const float4 Films[4] = { C0, C1, C2, C3 }, Coats[4] = { K0, K1, K2, K3 }, Tints[4] = { D0, D1, D2, D3 }, Thicks[4] = { T0, T1, T2, T3 }, Bodies[4] = { B0, B1, B2, B3 };\n"
			"const FSomaThickLook Is = SomaThickLooks(Map, Seen.w, SomaThickAt(Volume, VolumeSampler, Rest, From, Size).y, Films, Coats, Tints, Thicks, Bodies, RimColour, Takes, Faces, Looks, Rainbow, Much);\n"
			"Glows = Is.Glows;\n"
			"Stops = Is.Stops;\n"
			"Covers = Is.Covers;\n"
			"Rough = Is.Roughness;\n"
			"Shines = Is.Shines;\n"
			"Metal = Is.Metal;\n"
			"return Is.Colour;"));
		Films.ReadBy(Looks);
		Reads(Looks, TEXT("Volume"), Volume);
		Reads(Looks, TEXT("Rest"), Carried);
		Reads(Looks, TEXT("From"), From, 5);
		Reads(Looks, TEXT("Size"), Size);
		for (int32 k = 0; k < 4; ++k)
		{
			Reads(Looks, *FString::Printf(TEXT("T%d"), k), Four(*FString::Printf(TEXT("Thick%dColour"), k)), 5);
			Reads(Looks, *FString::Printf(TEXT("B%d"), k), Four(*FString::Printf(TEXT("Thick%dCoat"), k)), 5);
		}
		for (const TPair<const TCHAR*, ECustomMaterialOutputType>& Each : { TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Glows"), CMOT_Float3), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Stops"), CMOT_Float3), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Covers"), CMOT_Float1),
			TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Rough"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Shines"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("Metal"), CMOT_Float1) })
		{
			FCustomOutput& Output = Looks->AdditionalOutputs.AddDefaulted_GetRef();
			Output.OutputName = Each.Key;
			Output.OutputType = Each.Value;
		}
		Looks->RebuildOutputs();
		const int32 Glows = 1, Stops = 2, Covers = 3, Rough = 4, Shines = 5, Metal = 6;

		// How far behind it the nearest thing is that is seen through it: the mesh, or past the mesh's outline whatever is behind that.
		UClass* const DepthKind = FindFirstObject<UClass>(TEXT("MaterialExpressionSceneDepthWithoutWater"), EFindFirstObjectOptions::NativeFirst);
		if (!DepthKind)
		{
			UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: this engine has no node for the depth behind its water"));
			return false;
		}
		UMaterialExpression* BehindIt = NewObject<UMaterialExpression>(Material, DepthKind);
		Material->GetExpressionCollection().AddExpression(BehindIt);
		Graph.Nodes.Add(TEXT("BehindIt"), BehindIt);
		Graph.Nodes.Add(TEXT("ToIt"), Graph.Add<UMaterialExpressionPixelDepth>());

		// What it takes and scatters of the light: the engine's water does that all the way from the surface to what is behind, so it is told less for each cm by as much as the liquid is less than that way (as in M_SomaLiquidLayer).
		UMaterialExpressionCustom* Part = Code(CMOT_Float1, { TEXT("Seen"), TEXT("Faces"), TEXT("Looks"), TEXT("BehindIt"), TEXT("ToIt") },
			TEXT("const float C = saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
				"return min(Seen.w / sqrt(1.0 - (1.0 - C * C) / (1.45 * 1.45)) / max(BehindIt - ToIt, 0.01), 1.0);"));
		Graph.Nodes.Add(TEXT("Part"), Part);
		UMaterialExpressionCustom* Absorbs = Code(CMOT_Float3, { TEXT("Takes"), TEXT("Part"), TEXT("BehindIt"), TEXT("ToIt") }, TEXT("return Takes * Part + Films / max(BehindIt - ToIt, 0.01);"));
		Reads(Absorbs, TEXT("Films"), Looks, Stops);
		Graph.Nodes.Add(TEXT("Absorbs"), Absorbs);
		UMaterialExpressionCustom* ScattersHere = Code(CMOT_Float3, { TEXT("Scatters"), TEXT("Part") }, TEXT("return Scatters * Part;"));
		Graph.Nodes.Add(TEXT("ScattersHere"), ScattersHere);
		UMaterialExpressionSingleLayerWaterMaterialOutput* Water = Graph.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		Water->AbsorptionCoefficients.Connect(0, Absorbs);
		Water->ScatteringCoefficients.Connect(0, ScattersHere);
		// (The mist between it and what is seen past the mesh's outline: SomaLiquidMist.ush.)
		UMaterialExpressionCustom* Mist = Code(CMOT_Float4, { TEXT("BehindIt"), TEXT("ToIt") }, TEXT("return SomaLiquidMist(Parameters, ToIt, BehindIt);"));
		Mist->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidMist.ush"));
		Graph.Nodes.Add(TEXT("Mist"), Mist);
		Water->ColorScaleBehindWater.Connect(0, Graph.Code(CMOT_Float3, { TEXT("Mist") }, TEXT("return Mist.aaa;")));
		// The light that lamps send through it, as through the loose liquid (SomaLiquidLamps.ush), which stands for the light from the walls round it as well: the engine gives its water none of that, and the side of a coat that is turned away from the lamps was much darker than a film on
		// skin beside it. It is reckoned as if what the coat lies on were of the liquid, too, 12 cm of it, and not by the coat's own thickness: past the mesh's outline that is only a few points of the picture wide, and what a lamp sent through it from behind drew a bright line all round.
		// "ThickThrough": how much of it there is. (All of it is what a limb of nothing but glue would let through, and a coat that lets as much through glows.)
		Number(TEXT("ThickThrough"), 0.15f);
		UMaterialExpressionCustom* Lamps = Code(CMOT_Float3, { TEXT("Faces"), TEXT("Takes"), TEXT("Scatters"), TEXT("ScattersOn"), TEXT("ThickThrough") },
			TEXT("return SomaLiquidLamps(Parameters, normalize(Faces) * Parameters.TwoSidedSign, 12.0, Takes, Scatters, ScattersOn, 0.0) * Its * (Covers * ThickThrough);"));
		Lamps->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidLamps.ush"));
		Reads(Lamps, TEXT("Its"), Looks);
		Reads(Lamps, TEXT("Covers"), Looks, Covers);
		Graph.Nodes.Add(TEXT("Lamps"), Lamps);
		UMaterialExpressionCustom* Light = Code(CMOT_Float3, { TEXT("Lamps"), TEXT("Mist"), TEXT("Absorbs"), TEXT("ScattersHere"), TEXT("BehindIt"), TEXT("ToIt") },
			TEXT("return Glows + Lamps + Mist.rgb * (1.0 - Covers) * exp(-(Absorbs + ScattersHere) * max(BehindIt - ToIt, 0.0));"));
		Reads(Light, TEXT("Glows"), Looks, Glows);
		Reads(Light, TEXT("Covers"), Looks, Covers);

		UMaterialExpressionCustom* There = Code(CMOT_Float1, { TEXT("Seen"), TEXT("ThickSides"), TEXT("BehindIt"), TEXT("ToIt") },
			TEXT("return (Seen.w > 0.0 || dot(saturate(Map), 1.0) > 0.2) && (ThickSides > 0.5 || Parameters.TwoSidedSign > 0.0) && SomaThickIsBefore(ToIt, BehindIt, Moved) ? 1.0 : 0.0;"));
		Reads(There, TEXT("Map"), Films.Map, 5);
		Reads(There, TEXT("Moved"), CarriedMoved);
		UMaterialEditorOnlyData* const Has = Material->GetEditorOnlyData();
		Has->OpacityMask.Connect(0, There);
		Has->Normal.Connect(0, Faces);
		Has->WorldPositionOffset.Connect(0, Stands);
		Has->BaseColor.Connect(0, Looks);
		Has->EmissiveColor.Connect(0, Light);
		Has->Metallic.Connect(Metal, Looks);
		Has->Roughness.Connect(Rough, Looks);
		Has->Specular.Connect(Shines, Looks);
		Has->Opacity.Connect(Covers, Looks);
		return SomaLiquidLooksSave(Graph);
	}

	/** The small ripples that run over a pool by themselves, for its other nodes under the name "Ripples": how steep they are, and how bright the light is that comes through them (SomaLiquidRipples.ush). */
	void SomaLiquidLooksRipples(FSomaLiquidLooksGraph& Graph, std::initializer_list<const TCHAR*> Reads, const TCHAR* Text)
	{
		UMaterialExpressionCustom* Ripples = Graph.Code(CMOT_Float3, Reads, Text);
		Ripples->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidRipples.ush"));
		Graph.Nodes.Add(TEXT("Ripples"), Ripples);
	}

	/**
	 * The light that lies deep in a pool that stands on its side, as its surface shows it, for its other nodes under the name "Depth": how bright it is there, and how much further it has come (SomaLiquidRipples.ush, SomaDepthAt). For one whose light lies in its surface (PoolGlowDeep 0), and for one
	 * in a floor, which doesn't say where its edges are: 1, and no further. Bulge: the name of the node that says how far the surface bulges, or none. bSeesInto: whether anything is seen through the surface at all.
	 */
	void SomaLiquidLooksDepth(FSomaLiquidLooksGraph& Graph, const TCHAR* Bulge, bool bSeesInto)
	{
		UMaterialExpressionTransformPosition* Here = Graph.Add<UMaterialExpressionTransformPosition>();
		Here->TransformSourceType = TRANSFORMPOSSOURCE_World;
		Here->TransformType = TRANSFORMPOSSOURCE_Local;
		Here->Input.Connect(0, Graph.Parameter(TEXT("World")));
		Graph.Nodes.Add(TEXT("InPool"), Here);
		for (const auto& [Of, As] : { TPair<const TCHAR*, const TCHAR*>(TEXT("Faces"), TEXT("FacesInPool")), TPair<const TCHAR*, const TCHAR*>(TEXT("Looks"), TEXT("LooksInPool")) })
		{
			UMaterialExpressionTransform* Is = Graph.Add<UMaterialExpressionTransform>();
			Is->TransformSourceType = TRANSFORMSOURCE_World;
			Is->TransformType = TRANSFORM_Local;
			Is->Input.Connect(0, Graph.Parameter(Of));
			Graph.Nodes.Add(As, Is);
		}
		UMaterialExpressionCustom* Depth = Graph.Code(CMOT_Float2, { TEXT("InPool"), TEXT("FacesInPool"), TEXT("LooksInPool"), TEXT("Looks"), TEXT("OpensWide"), TEXT("OpensHigh"), TEXT("PoolGlowDeep"), TEXT("Bulges"), TEXT("T"), TEXT("PoolNet"), TEXT("PoolNetWide"), TEXT("Ripples") }, TEXT(""));
		FString Behind = TEXT("1.e6"), Bends = TEXT("0.0");
		if (UClass* DepthKind = bSeesInto ? FindFirstObject<UClass>(TEXT("MaterialExpressionSceneDepthWithoutWater"), EFindFirstObjectOptions::NativeFirst) : nullptr)
		{
			UMaterialExpression* BehindIt = NewObject<UMaterialExpression>(Graph.Material, DepthKind);
			Graph.Material->GetExpressionCollection().AddExpression(BehindIt);
			FCustomInput& Sees = Depth->Inputs.AddDefaulted_GetRef();
			Sees.InputName = TEXT("BehindIt");
			Sees.Input.Connect(0, BehindIt);
			FCustomInput& To = Depth->Inputs.AddDefaulted_GetRef();
			To.InputName = TEXT("ToIt");
			To.Input.Connect(0, Graph.Add<UMaterialExpressionPixelDepth>());
			// (along the way that one looks, and not straight on from the eye)
			Behind = TEXT("max(BehindIt - ToIt, 0.0) / max(abs(dot(normalize(Looks), View.ViewForward)), 0.2)");
		}
		if (Bulge)
		{
			int32 Index = 0;
			FCustomInput& Says = Depth->Inputs.AddDefaulted_GetRef();
			Says.InputName = TEXT("Bulge");
			Says.Input.Connect(Index, Graph.Source(FName(Bulge), Index));
			Bends = TEXT("Bulges * Bulge.x");
		}
		Depth->Code = FString::Printf(TEXT("BRANCH\n"
			"if (Bulges > 0.0 && PoolGlowDeep > 0.0)\n"
			"{\n"
			"	return SomaDepthAt(InPool, FacesInPool, LooksInPool, float2(0.5 * OpensWide, OpensHigh), PoolGlowDeep, %s, %s, T, PoolNet, PoolNetWide, Ripples.xy);\n"
			"}\n"
			"return float2(1.0, 0.0);"), *Behind, *Bends);
		Depth->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidRipples.ush"));
		Graph.Nodes.Add(TEXT("Depth"), Depth);
	}

	/**
	 * The surface of a pool: the engine's water shading with a layer of the liquid's own colour on top of it, which
	 * every lamp lights (what the liquid itself scatters is lit by the sun and the sky alone: in a room lit by
	 * lamps a liquid that was all scattering would be black). Each point's colour says how fast the surface is
	 * moving there (red) and how high it stands (green: 0.5 at rest); its texture coordinates go by the metre
	 * (USomaLiquidComponent), and where the parameter "Bulges" is 1 the second ones say how far it bulges there (USomaUprightPoolComponent), and the light that it glows with is seen through its surface (SomaLiquidLooksDepth). bMetal: of one that nobody sees into (SomaLiquidLooksLoose, Metal), so that whoever stands in it has its mirror round them and no black outline.
	 */
	bool SomaLiquidLooksPool(bool bMetal)
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(bMetal ? TEXT("M_SomaLiquidMetalPool") : TEXT("M_SomaLiquidPool"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = true;
		Material->SetShadingModel(MSM_SingleLayerWater);
		if (bMetal)
		{
			Graph.Solid();
		}
		// The sheen of colours: a thin film's colours go round with the angle it is seen at; here also with how high
		// the surface stands and how fast it moves (a ripple is a ring of colour), and slowly by themselves, in drifts
		// a metre or two across. The colours go round by a ripple's true height: a floor that is barely covered has
		// its ripples shown many times over (RidesShow) in how bright and how broken it is, but not in its colours,
		// or every ripple a few millimetres high would be a dozen rings of them.
		const FString Sheen = TEXT(
			"float3 N = normalize(Faces);\n"
			"float F = 1.0 - saturate(abs(dot(N, normalize(Looks))));\n"
			"float Drift = sin(At.x * 2.1 + T * 0.23) * sin(At.y * 1.7 - T * 0.19) + 0.6 * sin((At.x + At.y) * 1.3 + T * 0.11) + 0.35 * sin(At.x * 3.7 - At.y * 2.9 + T * 0.31);\n"
			"float Fine = sin(At.x * 23.0 + T * 1.1) * sin(At.y * 19.0 - T * 0.9);\n"
			"float Rides = ((Stands - 0.5) * 5.0 + Moves * 0.35) * RidesShow;\n"
			"float Phase = F * 1.7 + Drift * 0.21 + Fine * 0.03 + Rides / max(RidesShow, 1.0) * 0.6;\n"
			"float3 Rainbow = 0.5 + 0.5 * cos(6.2831853 * (Phase + float3(0.0, 0.33, 0.67)));\n"
			"float Patch = saturate(0.55 + 0.45 * Drift);\n");
		const FString Own = SomaLiquidLooksSheenOwn(TEXT("PoolColour"), TEXT("PoolRimColour"));
		SomaLiquidLooksVeins(Graph, true);
		// (a mesh that has no second texture coordinates gives its first ones, or anything, for them)
		UMaterialExpressionTextureCoordinate* Bulge = Graph.Add<UMaterialExpressionTextureCoordinate>();
		Bulge->CoordinateIndex = 1;
		Graph.Nodes.Add(TEXT("Bulge"), Bulge);
		SomaLiquidLooksRipples(Graph, { TEXT("At=Said"), TEXT("T"), TEXT("PoolNet"), TEXT("PoolNetWide") }, TEXT("return SomaRipplesAt(At, T, PoolNet, PoolNetWide);"));
		SomaLiquidLooksDepth(Graph, TEXT("Bulge"), !bMetal);
		// (its colour, paler where it is heaped up or seen slantwise; the sheen on that; and where it is broken, the
		// colour of broken water)
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Moves=ToldR"), TEXT("Stands=ToldG"), TEXT("At=Said"), TEXT("Faces"), TEXT("Looks"), TEXT("T"), TEXT("RidesShow"), TEXT("PoolColour"), TEXT("PoolRimColour"), TEXT("PoolRimByRides"), TEXT("PoolRimBySlant"),
				TEXT("Iridescence"), TEXT("PoolSheenStraight"), TEXT("PoolSheenSlant"), TEXT("PoolSheenPower"), TEXT("PoolSheenLevel"), TEXT("PoolBrokenColour"), TEXT("PoolBrokenBy"), TEXT("Vein"), TEXT("VeinColour"), TEXT("SheenOwn") },
			Sheen + Own + TEXT("float3 Its = lerp(PoolColour, PoolRimColour, saturate(Rides * PoolRimByRides + F * PoolRimBySlant));\n"
				"float Much = saturate(Iridescence * lerp(PoolSheenStraight, PoolSheenSlant, pow(F, max(PoolSheenPower, 0.01))));\n"
				"Its = lerp(Its, Rainbow * PoolSheenLevel, Much);\n"
				"Its = lerp(Its, VeinColour, Vein);\n"
				"return lerp(Its, PoolBrokenColour, saturate(Rides) * PoolBrokenBy);"));
		// (what it glows with: a colour of its own, and the sheen; a patchy sheen glows where the surface is disturbed)
		UMaterialExpressionCustom* Glows = Graph.Code(CMOT_Float3,
			{ TEXT("Moves=ToldR"), TEXT("Stands=ToldG"), TEXT("At=Said"), TEXT("Faces"), TEXT("Looks"), TEXT("T"), TEXT("RidesShow"), TEXT("PoolGlowColour"), TEXT("PoolGlowStraight"), TEXT("Iridescence"), TEXT("PoolPatchy"), TEXT("PoolGlow"), TEXT("Glows"), TEXT("PoolColour"), TEXT("PoolRimColour"), TEXT("SheenOwn"),
				TEXT("Depth"), TEXT("PoolTakes") },
			Sheen + Own + TEXT("float3 Lit = PoolGlowColour + Rainbow * (lerp(PoolGlowStraight, 1.0, F) * Iridescence);\n"
				"float By = lerp(1.0, Patch * (0.12 + 0.88 * saturate(abs(Rides) * 2.2)), PoolPatchy);\n"
				"return Lit * exp(-0.8 * PoolTakes * Depth.y) * (By * PoolGlow * Glows * Depth.x);"));
		// (its surface is never quite still: fine ripples a hand across, by which what it throws back shimmers)
		UMaterialExpressionCustom* Shimmers = Graph.Code(CMOT_Float3, { TEXT("At=Said"), TEXT("T"), TEXT("PoolShimmer"), TEXT("Ripples") },
			TEXT("float2 P = At * 9.0;\n"
				"float2 G = cos(dot(P, float2(1.7, 0.6)) + T * 0.9) * float2(1.7, 0.6) + cos(dot(P, float2(2.9, -1.3)) - T * 1.2) * float2(2.9, -1.3) + cos(dot(P, float2(-0.8, 2.3)) + T * 0.7) * float2(-0.8, 2.3);\n"
				"return normalize(float3(-G * (0.02 * PoolShimmer) - Ripples.xy, 1.0));"));
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, bMetal ? SomaLiquidLooksGleams(Graph, Colour, Glows, TEXT("Rough=PoolRoughness"), true) : Glows);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.Parameter(TEXT("Metal")));
		Material->GetEditorOnlyData()->Roughness.Connect(0, Graph.Parameter(TEXT("PoolRoughness")));
		Material->GetEditorOnlyData()->Specular.Connect(0, Graph.Parameter(TEXT("PoolShine")));
		Material->GetEditorOnlyData()->Normal.Connect(0, Shimmers);
		if (bMetal)
		{
			SomaLiquidLooksHallLeaves(Graph);
			return SomaLiquidLooksSave(Graph);
		}
		// (how much of the layer on top shows: most of it for a liquid that is milk; a little for one that is clear;
		// a patchy sheen lies on a fifth of the surface at the most where it is still)
		UMaterialExpressionCustom* Covers = Graph.Code(CMOT_Float1,
			{ TEXT("Moves=ToldR"), TEXT("Stands=ToldG"), TEXT("At=Said"), TEXT("T"), TEXT("RidesShow"), TEXT("PoolCovers"), TEXT("PoolPatchy"), TEXT("Iridescence"), TEXT("PoolCoversBroken"), TEXT("Vein") },
			TEXT("float Drift = sin(At.x * 2.1 + T * 0.23) * sin(At.y * 1.7 - T * 0.19) + 0.6 * sin((At.x + At.y) * 1.3 + T * 0.11) + 0.35 * sin(At.x * 3.7 - At.y * 2.9 + T * 0.31);\n"
				"float Rides = ((Stands - 0.5) * 5.0 + Moves * 0.35) * RidesShow;\n"
				"float Patch = saturate(0.55 + 0.45 * Drift);\n"
				"float Base = PoolCovers * lerp(1.0, Patch * Iridescence, PoolPatchy);\n"
				"Base += 0.5 * Vein * saturate(1.0 - Base);\n"
				"return saturate(Base + saturate(Rides) * PoolCoversBroken);"));
		// (a tenth of the light is left after so many cm of it, taken and scattered in the look's proportions)
		UMaterialExpressionCustom* Absorbs = Graph.Code(CMOT_Float3, { TEXT("PoolTakes"), TEXT("PoolSeenInto") }, TEXT("return PoolTakes * (2.3026 / max(PoolSeenInto, 0.01));"));
		UMaterialExpressionCustom* Scatters = Graph.Code(CMOT_Float3, { TEXT("PoolScatters"), TEXT("PoolSeenInto") }, TEXT("return PoolScatters * (2.3026 / max(PoolSeenInto, 0.01));"));
		Material->GetEditorOnlyData()->Opacity.Connect(0, Covers);
		UMaterialExpressionSingleLayerWaterMaterialOutput* Water = Graph.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		Water->AbsorptionCoefficients.Connect(0, Absorbs);
		Water->ScatteringCoefficients.Connect(0, Scatters);
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * The ice on a pool (USomaPoolIceComponent): the pool's own water shading, so that what is under it is seen through it where it is clear, with frost on top, which every lamp lights. It is there only where
	 * the pool is frozen: what is not is cut out, and the pool itself is seen. Each point's colour says how far it is frozen (red), cracked (green), and whether it melts (blue); its texture coordinates are the pool's,
	 * and the second ones say when it set and how high the wave stood there. So the pool's own ripples, sheen and pale crests stay in it as they were at that moment. What it looks like besides is in
	 * Shaders/Private/SomaLiquidIce.ush.
	 */
	bool SomaLiquidLooksIce()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidIce"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = true;
		Material->BlendMode = BLEND_Masked;
		Material->OpacityMaskClipValue = 0.5f;
		Material->SetShadingModel(MSM_SingleLayerWater);
		SomaLiquidLooksVeins(Graph, true);
		UMaterialExpressionTextureCoordinate* Froze = Graph.Add<UMaterialExpressionTextureCoordinate>();
		Froze->CoordinateIndex = 1;
		Graph.Nodes.Add(TEXT("Froze"), Froze);
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("IceSets")))->DefaultValue = 1.f;
		SomaLiquidLooksRipples(Graph, { TEXT("At=Said"), TEXT("T"), TEXT("Froze"), TEXT("PoolNet"), TEXT("PoolNetWide") }, TEXT("return SomaRipplesAt(At, min(T, Froze.x), PoolNet, PoolNetWide);"));
		SomaLiquidLooksDepth(Graph, nullptr, true);
		UMaterialExpressionCustom* Ice = Graph.Code(CMOT_Float4, { TEXT("At=Said"), TEXT("Cold=ToldR"), TEXT("Cracks=ToldG"), TEXT("Melts=ToldB"), TEXT("Looks"), TEXT("Froze"), TEXT("T"), TEXT("PoolShimmer"), TEXT("Ripples"), TEXT("IceSets"), TEXT("Frosts") },
			// (the pool's surface lies nearly level, and its texture coordinates go along its own two sides: the way to the eye along those, out of how the coordinates change over the world)
			TEXT("const float3 X = DDX(GetTranslatedWorldPosition(Parameters)), Y = DDY(GetTranslatedWorldPosition(Parameters));\n"
				"const float2 Gx = DDX(At), Gy = DDY(At);\n"
				"const float Whole = Gx.x * Gy.y - Gx.y * Gy.x;\n"
				"const float Over = 1.0 / (abs(Whole) > 1.e-14 ? Whole : 1.e-14);\n"
				"const float3 AlongU = normalize((X * Gy.y - Y * Gx.y) * Over), AlongV = normalize((Y * Gx.x - X * Gy.x) * Over);\n"
				"const float3 Eye = normalize(Looks);\n"
				"const FSomaIce Its = SomaIceAt(At, Cold, Cracks, Melts, float3(dot(Eye, AlongU), dot(Eye, AlongV), abs(Eye.z)), IceSets, Frosts, Froze.y);\n"
				// (the pool's fine ripples, as they are now or as they were when it set: M_SomaLiquidPool)
				"const float Then = min(T, Froze.x);\n"
				"const float2 P = At * 9.0;\n"
				"const float2 G = cos(dot(P, float2(1.7, 0.6)) + Then * 0.9) * float2(1.7, 0.6) + cos(dot(P, float2(2.9, -1.3)) - Then * 1.2) * float2(2.9, -1.3) + cos(dot(P, float2(-0.8, 2.3)) + Then * 0.7) * float2(-0.8, 2.3);\n"
				"Faces = normalize(float3(Its.Faces.xy / max(Its.Faces.z, 0.1) - G * (0.02 * PoolShimmer) - Ripples.xy, 1.0));\n"
				"return float4(Its.Covers, Its.White, Its.Rough, Its.Is);"));
		Ice->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidIce.ush"));
		FCustomOutput& Faces = Ice->AdditionalOutputs.AddDefaulted_GetRef();
		Faces.OutputName = TEXT("Faces");
		Faces.OutputType = CMOT_Float3;
		Ice->RebuildOutputs();
		static const TCHAR* const Parts[] = { TEXT("IceCovers"), TEXT("IceWhite"), TEXT("IceRough"), TEXT("IceIs") };
		for (int32 n = 0; n < UE_ARRAY_COUNT(Parts); ++n)
		{
			UMaterialExpressionComponentMask* Mask = Graph.Add<UMaterialExpressionComponentMask>();
			Mask->Input.Connect(0, Ice);
			Mask->R = n == 0;
			Mask->G = n == 1;
			Mask->B = n == 2;
			Mask->A = n == 3;
			Graph.Nodes.Add(Parts[n], Mask);
		}
		// (what the pool's own surface looks like there, M_SomaLiquidPool, with the wave that stood there and the sheen that lay on it; and over that the frost, white with a breath of what it is frozen out of, or clear ice, as
		// blue as ice is, or in the colour of a liquid on which little frost lies)
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Covers=IceCovers"), TEXT("White=IceWhite"), TEXT("At=Said"), TEXT("Froze"), TEXT("T"), TEXT("Faces"), TEXT("Looks"), TEXT("RidesShow"), TEXT("PoolColour"), TEXT("PoolRimColour"), TEXT("PoolRimByRides"),
				TEXT("PoolRimBySlant"), TEXT("PoolSheenStraight"), TEXT("PoolSheenSlant"), TEXT("PoolSheenPower"), TEXT("PoolSheenLevel"), TEXT("PoolBrokenColour"), TEXT("PoolBrokenBy"), TEXT("PoolCovers"), TEXT("PoolCoversBroken"),
				TEXT("PoolPatchy"), TEXT("Iridescence"), TEXT("Frosts"), TEXT("Vein"), TEXT("VeinColour"), TEXT("Cold=ToldR"), TEXT("IceSets"), TEXT("SheenOwn") },
			FString(TEXT("float Then = min(T, Froze.x), Rides = 0.25 * Froze.y * RidesShow;\n"
				"float F = 1.0 - saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
				"float Drift = sin(At.x * 2.1 + Then * 0.23) * sin(At.y * 1.7 - Then * 0.19) + 0.6 * sin((At.x + At.y) * 1.3 + Then * 0.11) + 0.35 * sin(At.x * 3.7 - At.y * 2.9 + Then * 0.31);\n"
				"float3 Rainbow = 0.5 + 0.5 * cos(6.2831853 * (F * 1.7 + Drift * 0.21 + Rides / max(RidesShow, 1.0) * 0.6 + float3(0.0, 0.33, 0.67)));\n")) + SomaLiquidLooksSheenOwn(TEXT("PoolColour"), TEXT("PoolRimColour")) + TEXT(
				"float3 Mine = lerp(PoolColour, PoolRimColour, saturate(Rides * PoolRimByRides + F * PoolRimBySlant));\n"
				"Mine = lerp(Mine, Rainbow * PoolSheenLevel, saturate(Iridescence * lerp(PoolSheenStraight, PoolSheenSlant, pow(F, max(PoolSheenPower, 0.01)))));\n"
				"Mine = lerp(Mine, VeinColour, Vein);\n"
				"Mine = lerp(Mine, PoolBrokenColour, saturate(Rides) * PoolBrokenBy);\n"
				"float Own = saturate(PoolCovers * (1.0 - 0.6 * PoolPatchy) + saturate(Rides) * PoolCoversBroken);\n"
				// (one that nobody sees into, like glue, shows its cold in its colour, or solid glue would look like the glue beside it)
				"Mine *= lerp(1.0, float3(0.40, 0.60, 0.86), 0.9 * saturate(PoolCovers) * IceSets * smoothstep(0.75, 1.0, Cold));\n"
				"float3 Clear = lerp(float3(0.22, 0.40, 0.50), PoolColour, max(saturate(PoolCovers), 1.0 - Frosts));\n"
				"float3 Frost = lerp(float3(0.80, 0.88, 0.94), PoolColour, 0.10 + 0.18 * saturate(PoolCovers));\n"
				"float3 Its = lerp(Clear, Frost, White);\n"
				"Its = lerp(Its, Its * (0.45 + 1.1 * Rainbow), 0.45 * saturate(Iridescence));\n"
				"return lerp(Mine, Its, Covers / max(Covers + Own * (1.0 - Covers), 0.001));"));
		UMaterialExpressionCustom* Covers = Graph.Code(CMOT_Float1, { TEXT("Covers=IceCovers"), TEXT("Froze"), TEXT("RidesShow"), TEXT("PoolCovers"), TEXT("PoolPatchy"), TEXT("PoolCoversBroken") },
			TEXT("float Own = saturate(PoolCovers * (1.0 - 0.6 * PoolPatchy) + saturate(0.25 * Froze.y * RidesShow) * PoolCoversBroken);\n"
				"return saturate(1.0 - (1.0 - Covers) * (1.0 - Own));"));
		UMaterialExpressionCustom* Glows = Graph.Code(CMOT_Float3, { TEXT("Covers=IceCovers"), TEXT("PoolGlowColour"), TEXT("PoolGlow"), TEXT("Glows"), TEXT("Depth"), TEXT("PoolTakes") },
			TEXT("return PoolGlowColour * exp(-0.8 * PoolTakes * Depth.y) * (PoolGlow * Glows * (1.0 - Covers) * Depth.x);"));
		UMaterialExpressionCustom* Absorbs = Graph.Code(CMOT_Float3, { TEXT("PoolTakes"), TEXT("PoolSeenInto") }, TEXT("return PoolTakes * (2.3026 / max(PoolSeenInto, 0.01));"));
		UMaterialExpressionCustom* Scatters = Graph.Code(CMOT_Float3, { TEXT("PoolScatters"), TEXT("PoolSeenInto") }, TEXT("return PoolScatters * (2.3026 / max(PoolSeenInto, 0.01)) + float3(0.0014, 0.0024, 0.0028);"));
		UMaterialExpressionConstant* Shines = Graph.Add<UMaterialExpressionConstant>();
		Shines->R = 0.35f;
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Glows);
		// (a metal is still one when it has set, only duller: it shows what is round it. Without that quicksilver in a dark room would be as bright as a sheet of paper, for what is no metal throws whatever light there is to all sides)
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.Code(CMOT_Float1, { TEXT("Covers=IceCovers"), TEXT("White=IceWhite"), TEXT("Metal") }, TEXT("return Metal * (1.0 - Covers * White);")));
		Material->GetEditorOnlyData()->Roughness.Connect(0, Graph.Parameter(TEXT("IceRough")));
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Covers);
		Material->GetEditorOnlyData()->OpacityMask.Connect(0, Graph.Parameter(TEXT("IceIs")));
		Material->GetEditorOnlyData()->Normal.Connect(1, Ice);
		UMaterialExpressionSingleLayerWaterMaterialOutput* Water = Graph.Add<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		Water->AbsorptionCoefficients.Connect(0, Absorbs);
		Water->ScatteringCoefficients.Connect(0, Scatters);
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * The liquid as mirrors have it where they are traced by rays (USomaLiquidMirrors): solid, for what a ray meets is lit by the light that is
	 * kept for it, and that knows of no water shading and of nothing behind a skin. So what would be seen through the liquid is
	 * reckoned: something as pale as skin or stone where it lies on that, and a dim room where it hangs in the air, dimmed and coloured by
	 * as much liquid as there is; and over it the liquid's own colour, as M_SomaLiquidLoose has it. bMixed: for several liquids drawn as one.
	 */
	bool SomaLiquidLooksTwin(bool bMixed)
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(bMixed ? TEXT("M_SomaLiquidTwinMixed") : TEXT("M_SomaLiquidTwin"));
		Graph.bMixed = bMixed;
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		SomaLiquidLooksVeins(Graph, false);
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("Said"), TEXT("Colour"), TEXT("RimColour"), TEXT("RimBy"), TEXT("Iridescence"), TEXT("SheenStraight"), TEXT("SheenSlant"), TEXT("SheenPower"), TEXT("SheenInAir"), TEXT("DeepensInAir"),
				TEXT("Shows"), TEXT("ShowsInAir"), TEXT("ShowsThin"), TEXT("Takes"), TEXT("Scatters"), TEXT("CoatColour"), TEXT("CoatShowsLeft"), TEXT("CoatTints"), TEXT("Vein"), TEXT("VeinColour"), TEXT("SheenOwn"), TEXT("Metal") },
			// (where it is only a film on what it lies on it looks as that does, as in M_SomaLiquidLoose)
			FString(TEXT("float On = saturate(Said.y), Cm = max(Said.x, 0.0);\n"
				"Cm -= 0.1 * On * smoothstep(0.0, 0.21, Cm) * (1.0 - smoothstep(0.21, 0.35, Cm));\n"
				"float Thin = On * (1.0 - Metal) * (1.0 - smoothstep(0.0, 0.25, Cm));\n"
				"float F = 1.0 - saturate(abs(dot(normalize(Faces), normalize(Looks))));\n"
				"float3 Rainbow = 0.5 + 0.5 * cos(6.2831853 * (F * 1.7 + float3(0.0, 0.33, 0.67)));\n")) + SomaLiquidLooksSheenOwn(TEXT("Colour"), TEXT("RimColour")) + TEXT(
				"float Slight = (1.0 - On) * (1.0 - saturate((Cm - 0.3) / 1.2));\n"
				"float3 Its = lerp(Colour, RimColour, saturate(F * RimBy));\n"
				"Its = lerp(Its, Rainbow, saturate(Iridescence * lerp(SheenStraight, SheenSlant, pow(F, max(SheenPower, 0.01))) * (1.0 - (1.0 - SheenInAir) * Slight)));\n"
				"Its = lerp(Its, pow(max(Its, 0.0), 1.5), Slight * DeepensInAir);\n"
				"Its = lerp(Its, VeinColour, Vein);\n"
				"Its = lerp(Its, CoatColour, Thin);\n"
				"float Own = lerp(lerp(ShowsThin, ShowsInAir, saturate((Cm - 0.3) / 1.2)), Shows, On);\n"
				"float Cover = saturate(lerp(Own + 0.5 * Vein * (1.0 - Own), CoatShowsLeft, Thin));\n"
				"float3 Stops = max(Takes + Scatters, 0.0001);\n"
				"float3 Lets = exp(-Stops * lerp(Cm, max(CoatTints, 0.0), Thin));\n"
				"float3 Seen = lerp(0.12, 0.45, On) * Lets + Scatters / Stops * (1.0 - Lets) * 0.3;\n"
				"return lerp(Seen, Its, Cover);"));
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.Parameter(TEXT("Metal")));
		Material->GetEditorOnlyData()->Roughness.Connect(0, Graph.Parameter(TEXT("Roughness")));
		Material->GetEditorOnlyData()->Specular.Connect(0, Graph.Parameter(TEXT("Shine")));
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * A pool as mirrors have it, solid as well: its own colour as M_SomaLiquidPool has it, and what would be seen into it, over a floor so deep under it (Deep, cm).
	 * What a mirror shows does not change with where it is seen from. A pool in one is mostly seen from some way off, slantwise: so it is drawn as it looks from there (F).
	 */
	bool SomaLiquidLooksTwinPool()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidTwinPool"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		SomaLiquidLooksVeins(Graph, true);
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Moves=ToldR"), TEXT("Stands=ToldG"), TEXT("RidesShow"), TEXT("PoolColour"), TEXT("PoolRimColour"), TEXT("PoolRimByRides"), TEXT("PoolRimBySlant"), TEXT("PoolBrokenColour"), TEXT("PoolBrokenBy"),
				TEXT("PoolSheenStraight"), TEXT("PoolSheenSlant"), TEXT("PoolSheenPower"), TEXT("PoolSheenLevel"), TEXT("PoolCovers"), TEXT("PoolPatchy"), TEXT("Iridescence"), TEXT("PoolCoversBroken"), TEXT("PoolTakes"), TEXT("PoolScatters"), TEXT("PoolSeenInto"), TEXT("Deep"), TEXT("Vein"), TEXT("VeinColour"), TEXT("SheenOwn") },
			TEXT("const float F = 0.6;\n"
				"float Rides = ((Stands - 0.5) * 5.0 + Moves * 0.35) * RidesShow;\n"
				"float3 Its = lerp(PoolColour, PoolRimColour, saturate(Rides * PoolRimByRides + F * PoolRimBySlant));\n"
				"Its = lerp(Its, lerp(0.5, 0.5 * (PoolColour + PoolRimColour), SheenOwn) * PoolSheenLevel, saturate(Iridescence * lerp(PoolSheenStraight, PoolSheenSlant, pow(F, max(PoolSheenPower, 0.01)))));\n"
				"Its = lerp(Its, VeinColour, Vein);\n"
				"Its = lerp(Its, PoolBrokenColour, saturate(Rides) * PoolBrokenBy);\n"
				"float Base = PoolCovers * lerp(1.0, 0.55 * Iridescence, PoolPatchy);\n"
				"Base += 0.5 * Vein * saturate(1.0 - Base);\n"
				"float Covers = saturate(Base + saturate(Rides) * PoolCoversBroken);\n"
				"float3 Whole = max(PoolTakes + PoolScatters, 0.0001);\n"
				"float3 Lets = exp(-Whole * (2.0 * 2.3026 * Deep / max(PoolSeenInto, 0.01)));\n"
				"float3 Seen = 0.25 * Lets + PoolScatters / Whole * (1.0 - Lets) * 0.3;\n"
				"return lerp(Seen, Its, Covers);"));
		UMaterialExpressionCustom* Glows = Graph.Code(CMOT_Float3,
			{ TEXT("Moves=ToldR"), TEXT("Stands=ToldG"), TEXT("RidesShow"), TEXT("PoolGlowColour"), TEXT("PoolGlowStraight"), TEXT("Iridescence"), TEXT("PoolPatchy"), TEXT("PoolGlow"), TEXT("Glows") },
			TEXT("float Rides = ((Stands - 0.5) * 5.0 + Moves * 0.35) * RidesShow;\n"
				"float3 Lit = PoolGlowColour + 0.5 * (lerp(PoolGlowStraight, 1.0, 0.6) * Iridescence);\n"
				"return Lit * (lerp(1.0, 0.55 * (0.12 + 0.88 * saturate(abs(Rides) * 2.2)), PoolPatchy) * PoolGlow * Glows);"));
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Glows);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.Parameter(TEXT("Metal")));
		Material->GetEditorOnlyData()->Roughness.Connect(0, Graph.Parameter(TEXT("PoolRoughness")));
		Material->GetEditorOnlyData()->Specular.Connect(0, Graph.Parameter(TEXT("PoolShine")));
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * The liquid that something solid has melted into (USomaMeltComponent): that thing's own look, out of photographs that were taken of it as it melted, drawn out and folded as the liquid
	 * runs. The skin says with its second and third texture coordinates where in the thing each point was (USomaFluidComponent::PourCut). All of the look is in SomaMelted.ush: here is only
	 * what that reads.
	 */
	bool SomaLiquidLooksMelted()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidMelted"));
		UMaterial* Material = Graph.Material;
		Material->TwoSided = false;
		Material->bTangentSpaceNormal = false;
		const TCHAR* const Reads = TEXT("/Plugin/SomaLiquid/Private/SomaMelted.ush");
		const auto Given = [&Graph](UMaterialExpressionCustom* To, const TCHAR* As, UMaterialExpression* From, int32 Output)
		{
			FCustomInput& Input = To->Inputs.AddDefaulted_GetRef();
			Input.InputName = As;
			Input.Input.Connect(Output, From);
		};
		TMap<FName, UMaterialExpression*> Once;
		const auto Photo = [&Graph, &Once](const TCHAR* Name) -> UMaterialExpression*
		{
			UMaterialExpression*& Made = Once.FindOrAdd(Name);
			if (!Made)
			{
				UMaterialExpressionTextureObjectParameter* Fresh = Graph.Add<UMaterialExpressionTextureObjectParameter>();
				Fresh->ParameterName = Name;
				Fresh->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/Black.Black"));
				Fresh->AutoSetSampleType();
				Fresh->Group = TEXT("Drawn");
				Made = Fresh;
			}
			return Made;
		};
		const auto Four = [&Graph, &Once](const TCHAR* Name, const FLinearColor& AsItComes) -> UMaterialExpression*
		{
			UMaterialExpression*& Made = Once.FindOrAdd(Name);
			if (!Made)
			{
				UMaterialExpressionVectorParameter* Fresh = Graph.Add<UMaterialExpressionVectorParameter>();
				Fresh->ParameterName = Name;
				Fresh->DefaultValue = AsItComes;
				Fresh->Group = TEXT("Drawn");
				Made = Fresh;
			}
			return Made;
		};
		UMaterialExpressionTextureCoordinate* From[2] = {};
		for (int32 n = 0; n < 2; ++n)
		{
			From[n] = Graph.Add<UMaterialExpressionTextureCoordinate>();
			From[n]->CoordinateIndex = 1 + n;
		}
		// (where the middle of the thing was: from the eye, as places in the picture are, for there are too few digits in a number for places from the world's own zero)
		UMaterialExpressionTransformPosition* Middle = Graph.Add<UMaterialExpressionTransformPosition>();
		Middle->Input.Connect(0, Four(TEXT("Middle"), FLinearColor(0.f, 0.f, 0.f, 0.f)));
		Middle->TransformSourceType = TRANSFORMPOSSOURCE_World;
		Middle->TransformType = TRANSFORMPOSSOURCE_TranslatedWorld;
		const auto Node = [&](std::initializer_list<const TCHAR*> Named, const TCHAR* Text)
		{
			UMaterialExpressionCustom* Made = Graph.Code(CMOT_Float3, Named, Text);
			Made->IncludeFilePaths.Add(Reads);
			Given(Made, TEXT("From0"), From[0], 0);
			Given(Made, TEXT("From1"), From[1], 0);
			Given(Made, TEXT("Middle"), Middle, 0);
			for (const TCHAR* const Name : { TEXT("PhotoColour"), TEXT("PhotoRelief"), TEXT("PhotoDeep"), TEXT("PhotoRest") })
			{
				Given(Made, Name, Photo(Name), 0);
			}
			// (all four of its numbers: the sixth of its outputs)
			Given(Made, TEXT("Turn"), Four(TEXT("Turn"), FLinearColor(0.f, 0.f, 0.f, 1.f)), 5);
			Given(Made, TEXT("Half"), Four(TEXT("Half"), FLinearColor(100.f, 100.f, 10.f, 10.f)), 5);
			Given(Made, TEXT("Its"), Four(TEXT("Its"), FLinearColor(1.f, 4.f, 1.f, 3.f)), 5);
			Given(Made, TEXT("Shows"), Four(TEXT("Shows"), FLinearColor(0.85f, 0.6f, 0.9f, 0.45f)), 5);
			Given(Made, TEXT("More"), Four(TEXT("More"), FLinearColor(0.5f, 0.5f, 0.f, 3.f)), 5);
			Given(Made, TEXT("Joints"), Four(TEXT("Joints"), FLinearColor(5.f, 0.8f, 0.f, 0.f)), 5);
			Given(Made, TEXT("Strays"), Four(TEXT("Strays"), FLinearColor(0.f, 20.f, 0.f, 0.f)), 5);
			return Made;
		};
		UMaterialExpressionCustom* Onto = Node({ TEXT("Faces"), TEXT("Said") },
			TEXT("return SomaMeltedOnto(float4(From0, From1), Faces, GetTranslatedWorldPosition(Parameters), Went, Middle, PhotoDeep, PhotoDeepSampler, Turn, Half, Its, More);"));
		Given(Onto, TEXT("Went"), SomaLiquidLooksWent(Graph), 0);
		// (where a point of the skin is, and where it was before the vertices were moved: by that alone both know alike how far it has gone)
		UMaterialExpressionWorldPosition* Was = Graph.Add<UMaterialExpressionWorldPosition>();
		Was->WorldPositionShaderOffset = WPT_CameraRelativeNoOffsets;
		// (and the frost on what of it is cold, which the colours of its skin's points say, once whoever draws has set "Chilled": as on the other liquids, SomaLiquidLooksFrosted)
		UMaterialExpressionCustom* Look = Node({ TEXT("Faces"), TEXT("Looks"), TEXT("Said"), TEXT("World"), TEXT("Red=ToldR"), TEXT("Green=ToldG"), TEXT("Chilled"), TEXT("Frosts") }, TEXT(
			"const float3 X = DDX(GetTranslatedWorldPosition(Parameters)), Y = DDY(GetTranslatedWorldPosition(Parameters));\n"
			"const float3 Own = SomaMeltedLook(float4(From0, From1), Faces, Looks, GetTranslatedWorldPosition(Parameters), Was, Middle, PhotoColour, PhotoColourSampler, PhotoRelief, PhotoReliefSampler, PhotoDeep, PhotoDeepSampler,\n"
			"	PhotoRest, PhotoRestSampler, Turn, Half, Its, Shows, More, Joints, Strays, OutFaces, OutRough, OutShines, OutOpen, OutMetal, OutInto);\n"
			"return SomaMeltedFrosted(Own, World, OutFaces, normalize(Looks), max(length(X), length(Y)), saturate(1.0 - Red) * Chilled, saturate(1.0 - Green) * Chilled, Frosts, OutRough, OutShines, OutOpen, OutMetal);"));
		Given(Look, TEXT("Was"), Was, 0);
		for (const TPair<const TCHAR*, ECustomMaterialOutputType>& Each : { TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutFaces"), CMOT_Float3), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutRough"), CMOT_Float1),
			TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutShines"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutOpen"), CMOT_Float1),
			TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutMetal"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutInto"), CMOT_Float1) })
		{
			FCustomOutput& Out = Look->AdditionalOutputs.AddDefaulted_GetRef();
			Out.OutputName = Each.Key;
			Out.OutputType = Each.Value;
		}
		Look->RebuildOutputs();
		Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Onto);
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Look);
		Material->GetEditorOnlyData()->Normal.Connect(1, Look);
		Material->GetEditorOnlyData()->Roughness.Connect(2, Look);
		Material->GetEditorOnlyData()->Specular.Connect(3, Look);
		Material->GetEditorOnlyData()->AmbientOcclusion.Connect(4, Look);
		Material->GetEditorOnlyData()->Metallic.Connect(5, Look);
		// (what is seen deep in a joint is as deep in the picture: what stands in front of it, its shadows and the dark of its corners go by that)
		Material->GetEditorOnlyData()->PixelDepthOffset.Connect(6, Look);
		Material->PixelDepthOffsetMode = PDOM_AlongCameraVector;
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * For the camera that photographs something solid (SomaMeltPhotos.cpp): what the engine's own captures don't hand out, how rough the thing is, how much of the light from all round gets to it, how much it throws
	 * back or how much of a metal it is (in one number: half of the one, or a half and half of the other), and in the fourth number 1 wherever there is anything at all. It takes the place of what makes a picture of light, and lets those numbers through as they are.
	 */
	bool SomaLiquidLooksPhotoRest()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidPhotoRest"));
		UMaterial* Material = Graph.Material;
		Material->MaterialDomain = MD_PostProcess;
		Material->BlendableLocation = BL_ReplacingTonemapper;
		Material->BlendableOutputAlpha = true;
		// (they are numbers and no light: however bright the picture is to be, they stay as they are)
		Material->bDisablePreExposureScale = true;
		const auto Reads = [&Graph](ESceneTextureId Which)
		{
			UMaterialExpressionSceneTexture* Made = Graph.Add<UMaterialExpressionSceneTexture>();
			Made->SceneTextureId = Which;
			Made->bFiltered = false;
			return Made;
		};
		const auto Node = [&Graph, &Reads](ECustomMaterialOutputType Gives, TConstArrayView<TPair<const TCHAR*, ESceneTextureId>> Of, const TCHAR* Text)
		{
			UMaterialExpressionCustom* Made = Graph.Add<UMaterialExpressionCustom>();
			Made->OutputType = Gives;
			Made->Code = Text;
			Made->Inputs.Reset();
			for (const TPair<const TCHAR*, ESceneTextureId>& Each : Of)
			{
				FCustomInput& Input = Made->Inputs.AddDefaulted_GetRef();
				Input.InputName = Each.Key;
				Input.Input.Connect(0, Reads(Each.Value));
			}
			return Made;
		};
		// (where nothing was drawn the depth is as it was cleared: that of the furthest there is)
		const TCHAR* const Any = TEXT("(Far.r < 0.9999 * ConvertFromDeviceZ(0.0) ? 1.0 : 0.0)");
		using FRead = TPair<const TCHAR*, ESceneTextureId>;
		UMaterialExpressionCustom* Says = Node(CMOT_Float3, { FRead(TEXT("Rough"), PPI_Roughness), FRead(TEXT("Open"), PPI_MaterialAO), FRead(TEXT("Metal"), PPI_Metallic), FRead(TEXT("Shine"), PPI_Specular), FRead(TEXT("Far"), PPI_SceneDepth) },
			*FString::Printf(TEXT("return float3(Rough.r, Open.r, Metal.r > 0.02 ? 0.5 + 0.5 * Metal.r : 0.5 * Shine.r) * %s;"), Any));
		UMaterialExpressionCustom* There = Node(CMOT_Float1, { FRead(TEXT("Far"), PPI_SceneDepth) }, *FString::Printf(TEXT("return %s;"), Any));
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Says);
		Material->GetEditorOnlyData()->Opacity.Connect(0, There);
		return SomaLiquidLooksSave(Graph);
	}

	/** A bead of a liquid: a solid glossy ball of its colour with its sheen, drawn in instances. */
	bool SomaLiquidLooksBead()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidBead"));
		UMaterial* Material = Graph.Material;
		Graph.UsedWith(TEXT("bUsedWithInstancedStaticMeshes"));
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("BeadColour"), TEXT("BeadSheen"), TEXT("Iridescence"), TEXT("RimColour"), TEXT("SheenOwn") },
			SomaLiquidLooksFilmSheen + SomaLiquidLooksSheenOwn(TEXT("BeadColour"), TEXT("RimColour")) + TEXT("return lerp(BeadColour, Rainbow, saturate(Much * BeadSheen * Iridescence));"));
		UMaterialExpressionCustom* Glows = Graph.Code(CMOT_Float3,
			{ TEXT("Faces"), TEXT("Looks"), TEXT("At=World"), TEXT("T"), TEXT("BeadSheen"), TEXT("Iridescence"), TEXT("BeadGlow"), TEXT("Glows"), TEXT("BeadColour"), TEXT("RimColour"), TEXT("SheenOwn") },
			SomaLiquidLooksFilmSheen + SomaLiquidLooksSheenOwn(TEXT("BeadColour"), TEXT("RimColour")) + TEXT("return Rainbow * (Much * BeadSheen * Iridescence * BeadGlow * Glows);"));
		UMaterialExpressionConstant* Shines = Graph.Add<UMaterialExpressionConstant>();
		Shines->R = 1.f;
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Glows);
		Material->GetEditorOnlyData()->Metallic.Connect(0, Graph.LooseMetal());
		Material->GetEditorOnlyData()->Roughness.Connect(0, Graph.Parameter(TEXT("BeadRoughness")));
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		return SomaLiquidLooksSave(Graph);
	}

	/** An air bubble in a column that glows by itself (USomaLiquidPillarComponent; SomaLiquidColumn.ush): solid, since only that is seen through the surface of the engine's water. Its middle looks as the liquid behind it does, and its rim is a mirror. */
	bool SomaLiquidLooksBubble()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidBubble"));
		UMaterial* Material = Graph.Material;
		for (const TPair<const TCHAR*, FLinearColor>& Each : { TPair<const TCHAR*, FLinearColor>(TEXT("BubbleLit"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("BubbleAt"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("BubbleUp"), FLinearColor(0.f, 0.f, 1.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("BubbleSize"), FLinearColor(50.f, 280.f, 38.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("BubbleEnds"), FLinearColor(1.f, 1.f, 60.f, 0.f)) })
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Each.Key;
			Given->DefaultValue = Each.Value;
			Given->Group = TEXT("Drawn");
			Graph.Nodes.Add(Each.Key, Given);
		}
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("BubbleDeep")))->DefaultValue = 60.f;
		SomaLiquidLooksKeeps(Graph, TEXT("BubbleAt"), TEXT("BubbleUp"), TEXT("BubbleSize"), TEXT("World"), false);
		Graph.HasBoth(TEXT("BubbleLit"), TEXT("LitIn"));
		Graph.HasBoth(TEXT("BubbleDeep"), TEXT("LitDeep"));
		const TCHAR* const File = TEXT("/Plugin/SomaLiquid/Private/SomaLiquidColumn.ush");
		UMaterialExpressionCustom* Shows = Graph.Code(CMOT_Float3, { TEXT("At=World"), TEXT("Faces"), TEXT("Looks"), TEXT("BubbleAt"), TEXT("BubbleUp"), TEXT("BubbleSize"), TEXT("BubbleEnds"), TEXT("BubbleLit"), TEXT("BubbleDeep"), TEXT("T") },
			TEXT("return SomaBubbleShows(At, Faces, Looks, BubbleAt, BubbleUp, BubbleSize, BubbleEnds, BubbleLit, BubbleDeep, T);"));
		Shows->IncludeFilePaths.Add(File);
		// (its own colour by the lamps round it: the rim is as pale as what it mirrors, and the middle nearly nothing)
		UMaterialExpressionCustom* Colour = Graph.Code(CMOT_Float3, { TEXT("Faces"), TEXT("Looks") }, TEXT("return lerp(0.03, 0.55, SomaBubbleRim(Faces, Looks)).xxx;"));
		Colour->IncludeFilePaths.Add(File);
		UMaterialExpressionConstant* Rough = Graph.Add<UMaterialExpressionConstant>();
		Rough->R = 0.12f;
		UMaterialExpressionConstant* Shines = Graph.Add<UMaterialExpressionConstant>();
		Shines->R = 1.f;
		Material->GetEditorOnlyData()->BaseColor.Connect(0, Colour);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Shows);
		Material->GetEditorOnlyData()->Roughness.Connect(0, Rough);
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * A current inside a wide column (USomaLiquidPillarComponent::MakeCurrent; SomaLiquidCurrent.ush), a strand of the column's own liquid that runs through it, or that once it has set into ice (bIce). Solid, since only that is seen through the surface of the engine's water, but for the pixels
	 * that it leaves out: so what is behind it is seen dimly. The mesh of a current says what that of a column says (SomaLiquidLooksColumn), and in the third texture coordinates how much of it is seen (0 to 1). Of the ice's only its faces count.
	 */
	bool SomaLiquidLooksCurrent(bool bIce)
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(bIce ? TEXT("M_SomaLiquidCurrentIce") : TEXT("M_SomaLiquidCurrent"));
		UMaterial* Material = Graph.Material;
		Material->BlendMode = BLEND_Masked;
		Material->DitherOpacityMask = true;
		// (dithered, a pixel is left out as often as it falls short of half a one over this)
		Material->OpacityMaskClipValue = 0.5f;
		for (const TPair<const TCHAR*, FLinearColor>& Each : { TPair<const TCHAR*, FLinearColor>(TEXT("ColumnAt"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("ColumnUp"), FLinearColor(0.f, 0.f, 1.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("ColumnSize"), FLinearColor(50.f, 280.f, 38.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("LitEnds"), FLinearColor(1.f, 1.f, 60.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("LitIn"), FLinearColor(0.f, 0.f, 0.f, 0.f)) })
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Each.Key;
			Given->DefaultValue = Each.Value;
			Given->Group = TEXT("Drawn");
			Graph.Nodes.Add(Each.Key, Given);
		}
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("LitDeep")))->DefaultValue = 60.f;
		CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("Hides")))->DefaultValue = 1.f;
		SomaLiquidLooksKeeps(Graph, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("World"), false);
		Graph.HasBoth(TEXT("LitIn"), TEXT("LitIn"));
		Graph.HasBoth(TEXT("LitDeep"), TEXT("LitDeep"));
		UMaterialExpressionCustom* Shows = nullptr;
		if (bIce)
		{
			// (it comes to an end so far along: the first texture coordinates)
			UMaterialExpressionVectorParameter* Gone = Graph.Add<UMaterialExpressionVectorParameter>();
			Gone->ParameterName = TEXT("CurrentEnds");
			Gone->DefaultValue = FLinearColor(1.e6f, 45.f, 0.f, 0.f);
			Gone->Group = TEXT("Drawn");
			Graph.Nodes.Add(TEXT("CurrentEnds"), Gone);
			Shows = Graph.Code(CMOT_Float4, { TEXT("At=World"), TEXT("Faces"), TEXT("Looks"), TEXT("Said"), TEXT("Gone=CurrentEnds"), TEXT("Colour"), TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"), TEXT("LitIn"), TEXT("LitDeep"), TEXT("T") },
				TEXT("return SomaCurrentIce(At, Faces, Looks, 1.0 - smoothstep(Gone.x, Gone.x + max(Gone.y, 1.0), Said.x), Colour, ColumnAt, ColumnUp, ColumnSize, LitEnds, LitIn, LitDeep, T, Skin);"));
		}
		else
		{
			for (const TPair<const TCHAR*, int32>& Each : { TPair<const TCHAR*, int32>(TEXT("Place"), 1), TPair<const TCHAR*, int32>(TEXT("Seen"), 2) })
			{
				UMaterialExpressionTextureCoordinate* Given = Graph.Add<UMaterialExpressionTextureCoordinate>();
				Given->CoordinateIndex = Each.Value;
				Graph.Nodes.Add(Each.Key, Given);
			}
			Graph.Nodes.Add(TEXT("Goes"), Graph.Add<UMaterialExpressionVertexTangentWS>());
			CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(TEXT("ColumnRuns")))->DefaultValue = 90.f;
			Shows = Graph.Code(CMOT_Float4, { TEXT("At=World"), TEXT("Faces"), TEXT("Goes"), TEXT("Looks"), TEXT("Has=Said"), TEXT("Place"), TEXT("Seen"), TEXT("Runs=ColumnRuns"), TEXT("Colour"), TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"), TEXT("LitIn"), TEXT("LitDeep"), TEXT("T") },
				TEXT("return SomaCurrentShows(At, Faces, Goes, Looks, Place.x, Place.y, Has.x, Runs, max(length(DDX(At)), length(DDY(At))), Seen.x, Seen.y, Colour, ColumnAt, ColumnUp, ColumnSize, LitEnds, LitIn, LitDeep, T, Skin);"));
		}
		FCustomOutput& Skin = Shows->AdditionalOutputs.AddDefaulted_GetRef();
		Skin.OutputName = TEXT("Skin");
		Skin.OutputType = CMOT_Float3;
		Shows->RebuildOutputs();
		Shows->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidCurrent.ush"));
		Graph.Nodes.Add(TEXT("Shows"), Shows);
		UMaterialExpressionCustom* Light = Graph.Code(CMOT_Float3, { TEXT("Shows") }, TEXT("return Shows.rgb;"));
		UMaterialExpressionCustom* Mask = Graph.Code(CMOT_Float1, { TEXT("Shows"), TEXT("Hides") }, TEXT("return saturate(Shows.w * Hides);"));
		// (what is faint doesn't mirror the lamps either)
		UMaterialExpressionCustom* Shines = bIce ? Graph.Code(CMOT_Float1, {}, TEXT("return 1.0;")) : Graph.Code(CMOT_Float1, { TEXT("Seen") }, TEXT("return 1.0 - saturate(Seen.y);"));
		UMaterialExpressionConstant* Rough = Graph.Add<UMaterialExpressionConstant>();
		Rough->R = bIce ? 0.2f : 0.12f;
		Material->GetEditorOnlyData()->BaseColor.Connect(1, Shows);
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Light);
		Material->GetEditorOnlyData()->Roughness.Connect(0, Rough);
		Material->GetEditorOnlyData()->Specular.Connect(0, Shines);
		Material->GetEditorOnlyData()->OpacityMask.Connect(0, Mask);
		return SomaLiquidLooksSave(Graph);
	}

	/**
	 * The picture of a camera that is inside a wide column (USomaLiquidPillarComponent; SomaLiquidColumn.ush): the engine draws its water from outside only, so in there the liquid was gone and what is in it hung in the open air. It goes over the lit picture before anything that belongs to the
	 * lens, and leaves each pixel as it is before which the column's front is drawn, or where there is no column.
	 */
	bool SomaLiquidLooksWithin()
	{
		FSomaLiquidLooksGraph Graph = SomaLiquidLooksBegin(TEXT("M_SomaLiquidWithin"));
		UMaterial* Material = Graph.Material;
		Material->MaterialDomain = MD_PostProcess;
		Material->BlendableLocation = BL_SceneColorBeforeDOF;
		for (const TPair<const TCHAR*, FLinearColor>& Each : { TPair<const TCHAR*, FLinearColor>(TEXT("ColumnAt"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("ColumnUp"), FLinearColor(0.f, 0.f, 1.f, 0.f)),
			TPair<const TCHAR*, FLinearColor>(TEXT("ColumnSize"), FLinearColor(0.f, 0.f, 0.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("LitEnds"), FLinearColor(1.f, 1.f, 60.f, 0.f)), TPair<const TCHAR*, FLinearColor>(TEXT("LitIn"), FLinearColor(0.f, 0.f, 0.f, 0.f)) })
		{
			UMaterialExpressionVectorParameter* Given = Graph.Add<UMaterialExpressionVectorParameter>();
			Given->ParameterName = Each.Key;
			Given->DefaultValue = Each.Value;
			Given->Group = TEXT("Drawn");
			Graph.Nodes.Add(Each.Key, Given);
		}
		for (const TPair<const TCHAR*, float>& Each : { TPair<const TCHAR*, float>(TEXT("ColumnRuns"), 0.f), TPair<const TCHAR*, float>(TEXT("ColumnRipples"), 1.f), TPair<const TCHAR*, float>(TEXT("LitDeep"), 60.f) })
		{
			CastChecked<UMaterialExpressionScalarParameter>(Graph.Parameter(Each.Key))->DefaultValue = Each.Value;
		}
		const auto Reads = [&Graph](const TCHAR* Name, ESceneTextureId Which)
		{
			UMaterialExpressionSceneTexture* Made = Graph.Add<UMaterialExpressionSceneTexture>();
			Made->SceneTextureId = Which;
			Made->bFiltered = false;
			Graph.Nodes.Add(Name, Made);
		};
		Reads(TEXT("Scene"), PPI_PostProcessInput0);
		Reads(TEXT("Far"), PPI_SceneDepth);
		Graph.Nodes.Add(TEXT("Eye"), Graph.Add<UMaterialExpressionCameraPositionWS>());
		// (all of the picture has the look that the liquid has where the eye is)
		SomaLiquidLooksKeeps(Graph, TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("Eye"), false);
		Graph.HasBoth(TEXT("LitIn"), TEXT("LitIn"));
		Graph.HasBoth(TEXT("LitDeep"), TEXT("LitDeep"));
		// (what is behind the far side is looked up where the line of sight gets to that goes on from there; toward the edge of the picture, beyond which there is nothing to look up, more and more where it is. Whatever stands in the liquid before it isn't seen a second time
		// beside itself for that)
		UMaterialExpressionCustom* Shows = Graph.Code(CMOT_Float3, { TEXT("Scene"), TEXT("Far"), TEXT("Eye"), TEXT("ColumnAt"), TEXT("ColumnUp"), TEXT("ColumnSize"), TEXT("LitEnds"), TEXT("LitIn"), TEXT("LitDeep"), TEXT("Runs=ColumnRuns"), TEXT("Much=ColumnRipples"), TEXT("Takes"), TEXT("Scatters"), TEXT("Glows"), TEXT("T") },
			TEXT("const float2 UV = GetViewportUV(Parameters);\n"
				"const float3 Ray = mul(float4(UV * float2(2.0, -2.0) + float2(-1.0, 1.0), 1.0, 0.0), ResolvedView.ScreenToTranslatedWorld).xyz, Sight = normalize(Ray);\n"
				"const float Fore = max(dot(Sight, ResolvedView.ViewForward), 0.05), Most = Far.r / Fore, Point = 2.0 * ResolvedView.ViewSizeAndInvSize.z / max(ResolvedView.ViewToClip[0][0] * length(Ray), 0.01);\n"
				"float3 Bent, Passes;\n"
				"float Exits;\n"
				"const float4 Adds = SomaPillarWithin(Eye, Sight, ColumnAt, ColumnUp, ColumnSize, LitEnds, LitIn, LitDeep, Takes + Scatters, Most, ResolvedView.NearPlane / Fore, T, 0.12 * Much, Runs, Point, Bent, Exits, Passes);\n"
				"float3 Sees = Scene.rgb;\n"
				"BRANCH\n"
				"if (Adds.w > 0.0 && Most > Exits)\n"
				"{\n"
				"	const float4 To = mul(float4(Sight * Exits + Bent * (Most - Exits) + ResolvedView.TranslatedWorldCameraOrigin, 1.0), ResolvedView.TranslatedWorldToClip);\n"
				"	const float2 Is = To.xy / max(To.w, 0.001), At = clamp(lerp(Is * float2(0.5, -0.5) + 0.5, UV, smoothstep(0.7, 1.0, max(abs(Is.x), abs(Is.y)))), 0.001, 0.999);\n"
				"	if (To.w > 0.0 && SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(At, PPI_SceneDepth), PPI_SceneDepth), PPI_SceneDepth, false).r > Exits * Fore)\n"
				"	{\n"
				"		Sees = SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(At, PPI_PostProcessInput0), PPI_PostProcessInput0), PPI_PostProcessInput0, true).rgb * ResolvedView.OneOverPreExposure;\n"
				"	}\n"
				"}\n"
				"return lerp(Scene.rgb, Sees * Passes + Adds.rgb * Glows, Adds.w);"));
		Shows->IncludeFilePaths.Add(TEXT("/Plugin/SomaLiquid/Private/SomaLiquidColumn.ush"));
		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Shows);
		return SomaLiquidLooksSave(Graph);
	}
}

int32 USomaLiquidLooksCommandlet::Main(const FString& Params)
{
	// (-Only=Twin: those whose name begins so, after "M_SomaLiquid", and no other)
	FString Only;
	FParse::Value(*Params, TEXT("Only="), Only);
	const TPair<const TCHAR*, TFunction<bool()>> All[] =
	{
		{ TEXT("Loose"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Loose); } },
		{ TEXT("Column"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Column); } },
		{ TEXT("ColumnTwoLooks"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::ColumnTwoLooks); } },
		{ TEXT("Mixed"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Mixed); } },
		{ TEXT("Layer"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Layer); } },
		{ TEXT("Film"), [] { return SomaLiquidLooksFilm(false); } },
		{ TEXT("FilmOver"), [] { return SomaLiquidLooksFilm(true); } },
		{ TEXT("FilmMap"), [] { return SomaLiquidLooksFilmMap(); } },
		{ TEXT("Thick"), [] { return SomaLiquidLooksThick(); } },
		{ TEXT("Pool"), [] { return SomaLiquidLooksPool(false); } },
		{ TEXT("Bead"), [] { return SomaLiquidLooksBead(); } },
		{ TEXT("Bubble"), [] { return SomaLiquidLooksBubble(); } },
		{ TEXT("Current"), [] { return SomaLiquidLooksCurrent(false); } },
		{ TEXT("CurrentIce"), [] { return SomaLiquidLooksCurrent(true); } },
		{ TEXT("Within"), [] { return SomaLiquidLooksWithin(); } },
		{ TEXT("Melted"), [] { return SomaLiquidLooksMelted(); } },
		{ TEXT("PhotoRest"), [] { return SomaLiquidLooksPhotoRest(); } },
		{ TEXT("Ice"), [] { return SomaLiquidLooksIce(); } },
		{ TEXT("Twin"), [] { return SomaLiquidLooksTwin(false); } },
		{ TEXT("TwinMixed"), [] { return SomaLiquidLooksTwin(true); } },
		{ TEXT("TwinPool"), [] { return SomaLiquidLooksTwinPool(); } },
		{ TEXT("Worn"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Worn); } },
		{ TEXT("Feathers"), [] { return SomaLiquidLooksFeathers(); } },
		{ TEXT("Rime"), [] { return SomaLiquidLooksRime(); } },
		{ TEXT("Metal"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::Metal); } },
		{ TEXT("MetalPool"), [] { return SomaLiquidLooksPool(true); } },
		{ TEXT("WornMetal"), [] { return SomaLiquidLooksLoose(ESomaLiquidSurface::WornMetal); } },
	};
	bool bAll = true, bAny = false;
	for (const TPair<const TCHAR*, TFunction<bool()>>& Each : All)
	{
		// (nothing begins with nothing, as the engine has it)
		if (Only.IsEmpty() || FString(Each.Key).StartsWith(Only))
		{
			bAll &= Each.Value();
			bAny = true;
		}
	}
	if (!bAny)
	{
		UE_LOG(LogSomaLiquid, Error, TEXT("SomaLiquidLooks: none of them begins with \"%s\""), *Only);
	}
	return bAll && bAny ? 0 : 1;
}

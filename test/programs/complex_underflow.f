C     parts of COMPLEX constants too small for their kind are 0, not -0,
C     but for an imaginary one beside a real one that is not
      COMPLEX Z
      COMPLEX*16 W,P,Q
      PARAMETER (P=(1D308,1D308)/(2D0,2D0),Q=(1D200,1D200)**2)
      Z=(1E-30,-1E-30)*(1E-30,0.)
      PRINT *,Z,1/AIMAG(Z)
      Z=(1E-30,-1E-30)/(1E30,0.)
      PRINT *,Z,1/AIMAG(Z)
      W=(1D-200,-1D-200)*(1D-200,0D0)
      PRINT *,W,1/DIMAG(W)
      W=(1D-200,-1D-200)/(1D200,0D0)
      PRINT *,W,1/DIMAG(W)
      W=(-1D-200,1D-200)*(1D-200,3D-200)
      PRINT *,W,1/DBLE(W)
      Z=(1E-20,-1E-30)*(1E-20,0.)
      PRINT *,Z,1/AIMAG(Z)
      W=(1D-100,-1D-300)/(1D200,0D0)
      PRINT *,W,1/DIMAG(W)
      W=(3D-200,1D-200)/(1D-200,1D-200)
      PRINT *,W
C     products of parts out of range in quotients, products and powers
      W=(1.234D-200,3.7D-200)/(3.3D-150,2.1D-150)
      PRINT *,W
      PRINT *,(1D308,1D308)/(2D0,2D0),(1D308,1D308)/(1D308,1D308)
      PRINT *,(1D300,1D-300)/(1D300,1D-300)
      PRINT *,(1D-310,3D-310)/(1D-320,0D0),(5D-324,5D-324)/(5D-324,0D0)
      PRINT *,(0D0,1D300)/(1D-10,1D-300),(1D200,1D-200)*(1D-300,1D300)
      PRINT *,(1D200,1D200)*(1D200,1D200),(1D200,1D200)*(1D200,2D200)
      PRINT *,(1D-160,1D-160)**(-1),(3D-170,-1D-170)**(-1)
      PRINT *,(1D-160,2D-160)*(1D-160,1D-160),(1D-160,2D-160)**2
      PRINT *,(1D200,1D200)**2,(2D-150,1D-150)**(-2)
      PRINT *,(9.4E-45,0E0)/(13E0,0E0),(1E-30,3E-30)/(3E-20,2E-20)
      PRINT *,(1D-200,-1D-200)*(1D-200,1D-200)
      PRINT *,P,Q
C     the exponent of a large power has room too
      PRINT *,(1D100,1D-100)**1000001,(3D0,4D0)**2147483647
      PRINT *,(2D0,1D-9)**2147483647,(3D0,4D0)**(-1000001)
      PRINT *,(3D0,4D0)**9223372036854775807_8
      END

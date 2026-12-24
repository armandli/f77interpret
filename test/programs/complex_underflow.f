C     parts of COMPLEX constants too small for their kind are 0, not -0,
C     but for an imaginary one beside a real one that is not
      COMPLEX Z
      COMPLEX*16 W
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
      END
